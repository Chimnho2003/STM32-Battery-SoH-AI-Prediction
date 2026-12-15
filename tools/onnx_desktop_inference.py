import numpy as np
import onnxruntime as ort
import pandas as pd

# 1. Load all input data
print("Loading data...")
inputs_array = np.load("clean_inputs.npy")

# 2. Create the ONNX Runtime session
model_path = "../model/student_model.onnx"
session = ort.InferenceSession(model_path)
input_name = session.get_inputs()[0].name

# Empty list for results
predictions = []

print(f"Predicting {len(inputs_array)} samples...")

# 3. Predict ONE SAMPLE AT A TIME
for i in range(len(inputs_array)):
    # Take one sample, keep the 2D shape (e.g. 1x100)
    single_input = inputs_array[i:i+1]

    # Run the model on one sample
    pred = session.run(None, {input_name: single_input})[0]

    # Get the predicted SOH value (flatten the array)
    soh_value = pred.flatten()[0]
    predictions.append(soh_value)

    # Print progress every 20,000 samples
    if (i + 1) % 20000 == 0:
        print(f"Processed: {i + 1} / {len(inputs_array)} samples")

# 4. Write results to CSV
df_preds = pd.DataFrame(predictions, columns=['Predicted_SOH'])
df_preds.to_csv("desktop_predictions.csv", index=False)

print("DONE. Predictions written to CSV.")