# ML pipeline (M2)
1. Flash the wearable with `-DCOLLECT_MODE` (uncomment in platformio.ini).
2. `pip install -r requirements.txt`
3. Record data: `python collect_data.py <PORT> <label>` - at least ~10 min per class, several people, different speeds.
   **Safety: fall onto a mattress/cushions only!**
4. `python train_model.py` -> prints accuracy + confusion matrix, writes `model_data.h`.
5. Give `model_data.h` to M1.

Tip: keep a log of every experiment (features, accuracy). It becomes Report Section 4 for free.
