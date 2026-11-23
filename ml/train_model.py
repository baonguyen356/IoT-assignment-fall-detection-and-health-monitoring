"""Train a small fall-detection model and export it for the ESP32 (T05).

Pipeline: CSVs -> windows -> label by impact peak -> features -> normalise -> small MLP
          -> grouped cross-validation (experiment table) -> held-out test -> int8 TFLite -> model_data.h

Run:   python train_model.py                       # real data in data/
       python train_model.py --data data_synth     # smoke test only (see gen_synthetic_data.py)
Outputs (in out/): experiments.csv, metrics.json, confusion_matrix.png, per_activity_fpr.png,
                   model.tflite, model_data.h, parity_vectors.csv
"""
import argparse, glob, json, os
import numpy as np, pandas as pd

from features import WINDOW, STEP, FEATURE_SETS, FEATURE_NAMES, features, threshold_rule_score

FALL_LABELS = {"fall"}        # every other label is "not fall" (ADL + hard negatives such as jump, nearfall)
PEAK_G = 2.0                  # |a| above this inside a "fall" recording = impact candidate
PEAK_GAP = 150                # samples (3 s) between two events in one recording
PEAK_MARGIN = 10              # impact must be >= 0.2 s away from the window edges
FW_THRESHOLD = 0.8            # firmware sends an alarm when score > 0.8 (main.cpp), so this is the operating point
SEED = 42


# ----------------------------------------------------------------------------- data
def parse_name(path):
    """<label>_<subject>_<timestamp>.csv ; old files <label>_<timestamp>.csv get subject 'unknown'."""
    parts = os.path.splitext(os.path.basename(path))[0].split("_")
    label = parts[0]
    subject = parts[1] if len(parts) >= 3 else "unknown"
    return label, subject


def find_impacts(mag):
    peaks, i = [], 0
    while i < len(mag):
        if mag[i] > PEAK_G:
            j = i + int(np.argmax(mag[i:i + 25]))
            peaks.append(j)
            i = j + PEAK_GAP
        else:
            i += 1
    return peaks


def load_windows(data_dir):
    X, y, label, subject, rec = [], [], [], [], []
    stats = {"files": 0, "fall_events": 0, "dropped_fall_windows": 0}
    for path in sorted(glob.glob(os.path.join(data_dir, "*.csv"))):
        lab, subj = parse_name(path)
        arr = pd.read_csv(path)[["ax", "ay", "az"]].values.astype(np.float32)
        stats["files"] += 1
        is_fall = lab in FALL_LABELS
        if is_fall:
            peaks = find_impacts(np.linalg.norm(arr, axis=1))
            stats["fall_events"] += len(peaks)
        for s in range(0, len(arr) - WINDOW + 1, STEP):
            if is_fall:
                has_peak = any(s + PEAK_MARGIN <= p < s + WINDOW - PEAK_MARGIN for p in peaks)
                if not has_peak:
                    # standing before / lying after the fall: ambiguous, neither a fall window nor a clean negative
                    stats["dropped_fall_windows"] += 1
                    continue
                y.append(1)
            else:
                y.append(0)
            X.append(arr[s:s + WINDOW]); label.append(lab); subject.append(subj); rec.append(os.path.basename(path))
    return np.array(X), np.array(y), np.array(label), np.array(subject), np.array(rec), stats


def group_ids(subject, rec):
    """Split by subject when there are >= 3 of them (generalisation to NEW people), else by recording file."""
    known = set(subject) - {"unknown"}
    if len(known) >= 3 and "unknown" not in set(subject):
        return subject, "subject"
    return rec, "recording"


def holdout_split(y, groups, test_frac=0.25):
    from sklearn.model_selection import GroupShuffleSplit
    for seed in range(SEED, SEED + 200):
        tr, te = next(GroupShuffleSplit(1, test_size=test_frac, random_state=seed).split(y, y, groups))
        if len(set(y[tr])) == 2 and len(set(y[te])) == 2:
            return tr, te
    raise SystemExit("Could not make a group split with both classes in train and test: record more subjects/files.")


# ----------------------------------------------------------------------------- model
def build_mlp(n_in, hidden):
    import tensorflow as tf
    layers = [tf.keras.layers.Input(shape=(n_in,))]
    layers += [tf.keras.layers.Dense(h, activation="relu") for h in hidden]
    layers += [tf.keras.layers.Dense(1, activation="sigmoid")]
    m = tf.keras.Sequential(layers)
    m.compile("adam", "binary_crossentropy")
    return m


def fit(Ftr, ytr, hidden, epochs, seed=SEED):
    import tensorflow as tf
    tf.keras.utils.set_random_seed(seed)
    mean, std = Ftr.mean(0), Ftr.std(0) + 1e-6
    m = build_mlp(Ftr.shape[1], hidden)
    n_pos, n_neg = int(ytr.sum()), int(len(ytr) - ytr.sum())
    cw = {0: len(ytr) / (2 * max(n_neg, 1)), 1: len(ytr) / (2 * max(n_pos, 1))}
    m.fit((Ftr - mean) / std, ytr, epochs=epochs, batch_size=32, class_weight=cw, verbose=0)
    return m, mean, std


def metrics(y, prob, thr):
    from sklearn.metrics import roc_auc_score
    pred = (prob > thr).astype(int)
    tp = int(((pred == 1) & (y == 1)).sum()); tn = int(((pred == 0) & (y == 0)).sum())
    fp = int(((pred == 1) & (y == 0)).sum()); fn = int(((pred == 0) & (y == 1)).sum())
    prec = tp / (tp + fp) if tp + fp else 0.0
    rec = tp / (tp + fn) if tp + fn else 0.0
    spec = tn / (tn + fp) if tn + fp else 0.0
    f1 = 2 * prec * rec / (prec + rec) if prec + rec else 0.0
    auc = float(roc_auc_score(y, prob)) if len(set(y)) == 2 else float("nan")
    return dict(tp=tp, fp=fp, fn=fn, tn=tn, precision=prec, recall=rec, specificity=spec, f1=f1,
                accuracy=(tp + tn) / len(y), auc=auc)


def feature_matrix(X, n):
    return np.array([features(w, n) for w in X], dtype=np.float32)


# ----------------------------------------------------------------------------- export
def export_tflite(model, mean, std, Ftr, F_test, y_test, out_dir, fset):
    import tensorflow as tf
    idx = np.random.default_rng(SEED).permutation(len(Ftr))[:300]

    def rep():
        for i in idx:
            yield [((Ftr[i:i + 1] - mean) / std).astype(np.float32)]

    conv = tf.lite.TFLiteConverter.from_keras_model(model)
    conv.optimizations = [tf.lite.Optimize.DEFAULT]
    conv.representative_dataset = rep
    conv.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    conv.inference_input_type = tf.int8
    conv.inference_output_type = tf.int8
    blob = conv.convert()
    open(os.path.join(out_dir, "model.tflite"), "wb").write(blob)

    it = tf.lite.Interpreter(model_content=blob); it.allocate_tensors()
    ind, outd = it.get_input_details()[0], it.get_output_details()[0]
    s_in, z_in = ind["quantization"]; s_out, z_out = outd["quantization"]

    def quant(f):
        return np.clip(np.round((f - mean) / std / s_in + z_in), -128, 127).astype(np.int8)

    def run(f):
        it.set_tensor(ind["index"], quant(f)[None, :]); it.invoke()
        return float((int(it.get_tensor(outd["index"])[0, 0]) - z_out) * s_out)

    probs_q = np.array([run(f) for f in F_test])
    ops = sorted({d["op_name"] for d in it._get_ops_details()} - {"DELEGATE"})
    return blob, probs_q, dict(s_in=float(s_in), z_in=int(z_in), s_out=float(s_out), z_out=int(z_out), ops=ops), quant


def write_header(path, blob, mean, std, q, fset, n_feat, hidden):
    arr = lambda v: ", ".join(f"{float(x):.8g}f" for x in v)
    with open(path, "w") as f:
        f.write("// auto-generated by ml/train_model.py - do not edit by hand\n#pragma once\n")
        f.write(f"// feature set: {fset} ({n_feat} features: {', '.join(FEATURE_NAMES[:n_feat])})\n")
        f.write(f"// network: {n_feat} -> {' -> '.join(map(str, hidden))} -> 1 (sigmoid), int8 in/out\n")
        f.write(f"// TFLite-Micro ops needed: {', '.join(q['ops'])}\n")
        f.write(f"constexpr int   kWindowSize = {WINDOW};\n")
        f.write(f"constexpr int   kNumFeatures = {n_feat};\n")
        f.write(f"constexpr float kFeatMean[kNumFeatures] = {{{arr(mean)}}};\n")
        f.write(f"constexpr float kFeatStd[kNumFeatures]  = {{{arr(std)}}};\n")
        f.write(f"constexpr float kInputScale = {q['s_in']:.10g}f;\nconstexpr int kInputZeroPoint = {q['z_in']};\n")
        f.write(f"constexpr float kOutputScale = {q['s_out']:.10g}f;\nconstexpr int kOutputZeroPoint = {q['z_out']};\n")
        f.write("alignas(8) const unsigned char g_model[] = {")
        f.write(",".join(str(b) for b in blob))
        f.write(f"}};\nconst unsigned int g_model_len = {len(blob)};\n")


# ----------------------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", default="data")
    ap.add_argument("--out", default="out")
    ap.add_argument("--epochs", type=int, default=60)
    ap.add_argument("--quick", action="store_true", help="fewer experiments (smoke test)")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)

    X, y, label, subject, rec, st = load_windows(a.data)
    assert len(X) > 0, f"No data found in {a.data}/ - run collect_data.py first"
    groups, gname = group_ids(subject, rec)
    print(f"{st['files']} files, {len(X)} windows ({int(y.sum())} fall / {int((1 - y).sum())} not fall), "
          f"{st['fall_events']} fall events, {st['dropped_fall_windows']} ambiguous fall-file windows dropped")
    print(f"subjects: {sorted(set(subject))}; splitting by {gname}")
    tr, te = holdout_split(y, groups)
    print(f"train: {len(tr)} windows / {len(set(groups[tr]))} {gname}s | test: {len(te)} windows / {len(set(groups[te]))} {gname}s")

    # ---- baseline: the threshold rule that runs in the firmware today
    base_prob = np.array([threshold_rule_score(w) for w in X[te]])
    base = metrics(y[te], base_prob, FW_THRESHOLD)

    # ---- experiments: grouped CV on the training part only
    from sklearn.model_selection import GroupKFold
    configs = [(fs, h) for fs in FEATURE_SETS for h in [(8,), (16, 8), (32, 16)]]
    if a.quick:
        configs = [("basic", (8,)), ("extended", (16, 8))]
    Fall = {fs: feature_matrix(X, n) for fs, n in FEATURE_SETS.items()}
    n_splits = min(4, len(set(groups[tr])))
    rows = []
    for fs, hidden in configs:
        F = Fall[fs]; f1s, recs, specs = [], [], []
        for k, (a_i, b_i) in enumerate(GroupKFold(n_splits).split(tr, groups=groups[tr])):
            ia, ib = tr[a_i], tr[b_i]
            if len(set(y[ia])) < 2 or len(set(y[ib])) < 2:
                continue
            m, mu, sd = fit(F[ia], y[ia], hidden, a.epochs)
            r = metrics(y[ib], m.predict((F[ib] - mu) / sd, verbose=0).ravel(), FW_THRESHOLD)
            f1s.append(r["f1"]); recs.append(r["recall"]); specs.append(r["specificity"])
        n_params = sum(int(np.prod(w.shape)) for w in build_mlp(F.shape[1], hidden).get_weights())
        rows.append(dict(features=fs, n_features=F.shape[1], hidden="-".join(map(str, hidden)), params=n_params,
                         cv_folds=len(f1s), cv_f1=np.mean(f1s) if f1s else np.nan, cv_f1_std=np.std(f1s) if f1s else np.nan,
                         cv_recall=np.mean(recs) if recs else np.nan, cv_specificity=np.mean(specs) if specs else np.nan))
        print(rows[-1])
    exp = pd.DataFrame(rows).sort_values(["cv_f1", "params"], ascending=[False, True])
    exp.to_csv(os.path.join(a.out, "experiments.csv"), index=False)
    best = exp.iloc[0]
    fset, hidden = best["features"], tuple(int(h) for h in best["hidden"].split("-"))
    n_feat = FEATURE_SETS[fset]; F = Fall[fset]
    print(f"\nbest config: features={fset}, hidden={hidden}")

    # ---- final model: train on all training groups, evaluate once on the held-out test groups
    model, mean, std = fit(F[tr], y[tr], hidden, a.epochs)
    prob_f = model.predict((F[te] - mean) / std, verbose=0).ravel()
    blob, prob_q, q, quant = export_tflite(model, mean, std, F[tr], F[te], y[te], a.out, fset)
    res = {"split_by": gname, "n_train_windows": len(tr), "n_test_windows": len(te), "data_stats": st,
           "best_config": {"features": fset, "hidden": list(hidden)}, "threshold": FW_THRESHOLD,
           "threshold_rule_baseline": base,
           "model_float32": metrics(y[te], prob_f, FW_THRESHOLD), "model_float32_thr0.5": metrics(y[te], prob_f, 0.5),
           "model_int8": metrics(y[te], prob_q, FW_THRESHOLD), "tflite_bytes": len(blob), "quantization": q}
    # per-activity false-positive rate (which ADL fool the detector?)
    per = {}
    for lab in sorted(set(label[te])):
        idx = np.where(label[te] == lab)[0]
        if lab in FALL_LABELS:
            per[lab] = dict(n=len(idx), detected=float((prob_q[idx] > FW_THRESHOLD).mean()),
                            baseline_detected=float((base_prob[idx] > FW_THRESHOLD).mean()))
        else:
            per[lab] = dict(n=len(idx), false_alarm_rate=float((prob_q[idx] > FW_THRESHOLD).mean()),
                            baseline_false_alarm_rate=float((base_prob[idx] > FW_THRESHOLD).mean()))
    res["per_activity_test"] = per
    json.dump(res, open(os.path.join(a.out, "metrics.json"), "w"), indent=2)

    print("\n=== held-out test ===")
    for k in ("threshold_rule_baseline", "model_float32", "model_int8"):
        r = res[k]; print(f"{k:26s} P={r['precision']:.3f} R={r['recall']:.3f} Spec={r['specificity']:.3f} "
                          f"F1={r['f1']:.3f} AUC={r['auc']:.3f}  [TP={r['tp']} FP={r['fp']} FN={r['fn']} TN={r['tn']}]")
    print("per-activity:", json.dumps(per, indent=1))
    plots(res, per, a.out)

    write_header(os.path.join(a.out, "model_data.h"), blob, mean, std, q, fset, n_feat, hidden)
    # parity vectors: raw window + python features + quantised input, checked by cpp/test_parity.cpp
    sel = np.random.default_rng(SEED).choice(len(te), size=min(30, len(te)), replace=False)
    with open(os.path.join(a.out, "parity_vectors.csv"), "w") as f:
        for i in sel:
            w = X[te][i]; fe = F[te][i]
            f.write(",".join(f"{v:.6f}" for v in w.reshape(-1)) + "|" + ",".join(f"{v:.6f}" for v in fe)
                    + "|" + ",".join(str(int(v)) for v in quant(fe)) + "\n")
    print(f"\nmodel_data.h written ({len(blob)} bytes model). Copy out/model_data.h and cpp/fall_features.h "
          f"to firmware/wearable_node/src/ ; run cpp/test_parity.cpp to prove Python == C++.")


def plots(res, per, out):
    import matplotlib; matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    r = res["model_int8"]
    cm = np.array([[r["tn"], r["fp"]], [r["fn"], r["tp"]]])
    fig, ax = plt.subplots(figsize=(3.6, 3.2))
    ax.imshow(cm, cmap="Blues")
    for (i, j), v in np.ndenumerate(cm):
        ax.text(j, i, str(v), ha="center", va="center", color="white" if v > cm.max() / 2 else "black", fontsize=13)
    ax.set_xticks([0, 1], ["not fall", "fall"]); ax.set_yticks([0, 1], ["not fall", "fall"])
    ax.set_xlabel("predicted"); ax.set_ylabel("actual"); ax.set_title(f"int8 model, threshold {res['threshold']}")
    fig.tight_layout(); fig.savefig(os.path.join(out, "confusion_matrix.png"), dpi=200); plt.close(fig)

    adl = {k: v for k, v in per.items() if "false_alarm_rate" in v}
    if adl:
        fig, ax = plt.subplots(figsize=(5, 3))
        xs = np.arange(len(adl)); w = 0.38
        ax.bar(xs - w / 2, [v["baseline_false_alarm_rate"] for v in adl.values()], w, label="threshold rule")
        ax.bar(xs + w / 2, [v["false_alarm_rate"] for v in adl.values()], w, label="TinyML int8")
        ax.set_xticks(xs, list(adl), rotation=30); ax.set_ylabel("false-alarm rate (windows)")
        ax.legend(); fig.tight_layout(); fig.savefig(os.path.join(out, "per_activity_fpr.png"), dpi=200); plt.close(fig)


if __name__ == "__main__":
    main()
