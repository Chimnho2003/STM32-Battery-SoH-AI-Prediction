# Operating flow

Derived from the firmware source (`firmware/full_cycling_ai/Core/Src/app_logic.c`, `data_processing.c`), not from the slides.

## 1. Cycling state machine (`App_Logic_Task`, called every loop, sampled every 1 s)

```mermaid
flowchart TD
    A([Reset]) --> B{Switch 1 on PE14<br/>closed to GND?}
    B -- yes --> CHG
    B -- no --> DIS
    DIS["DISCHARGE<br/>charger relay OFF, fan relay ON<br/>stream DATA every 1 s"] -->|V ≤ 2.75 V| R1["RELAX 1<br/>both relays OFF, 300 s"]
    R1 -->|300 s elapsed<br/>reset coulomb offset and log buffer| CHG["CHARGE (CCCV by TP4056)<br/>charger relay ON, fan relay OFF<br/>log (V, Q) while 3.6 V ≤ V ≤ 4.1 V"]
    CHG -->|I below 48 mA for 10 s| AI["PROCESS_AI<br/>Data_Process_Prepare_AI()<br/>AI_Run() on the 100-feature vector"]
    AI -->|preprocess OK| OK["Send 'SoH Prediction: xx.xx %'<br/>show SoH on LCD"]
    AI -->|preprocess error| ER["Send 'ER, PREPROCESS_FAILED, CODE: n'<br/>show error on LCD"]
    OK --> R2["RELAX 2<br/>both relays OFF, 300 s"]
    ER --> R2
    R2 -->|300 s elapsed| DIS
```

| Constant | Value | Meaning |
|---|---|---|
| `DISCHARGE_CUTOFF_VOLTAGE` | 2.75 V | End of discharge |
| `CHARGE_CUTOFF_CURRENT` | 0.048 A (0.02 C of a 2400 mAh cell) | End of CV charge, must hold for 10 s |
| `RELAX_DELAY_MS` | 300 000 ms | Rest after discharge and after charge |
| `SAMPLE_PERIOD_MS` | 1000 ms | Sampling and UART streaming period |
| `MAX_LOG_SAMPLES` | 30 000 | Fixed-point (×10⁴) charge log buffer |

UART stream format (USART3, 115200 baud), one line per second:

```text
DATA: <FLAG>, <V> V, <I> A, <P> W, <Q> mAh      FLAG = ADIS | RLX_D | CHG | AI | RLX_C
SoH Prediction: <xx.xx> %
```

`tools/data_logger.py` splits this stream into one comma-separated values (CSV) file per phase and keeps a `soh_results.csv` summary. Note: the firmware tags discharge rows `ADIS`, while the logger's name table expects `DIS`; the logger falls back to the flag itself, so discharge files are named `adis_<date>.csv`.

## 2. Feature extraction on the MCU (`Data_Process_Prepare_AI`)

```mermaid
flowchart TD
    L[Charge log: voltage, capacity<br/>3.6 V to 4.1 V] --> C[Clean: keep only samples whose voltage<br/>rises by more than 0.1 mV]
    C --> S[Split 3.6 to 4.1 V into<br/>10 segments of 0.05 V]
    S --> F{Segment has 6 or more points?}
    F -- no --> Z[Fill its 10 features with 0]
    F -- yes --> G["10 features per segment:<br/>kurtosis, skewness, median capacity,<br/>6 coefficients of a degree-5 least-squares fit<br/>of capacity vs voltage (Gauss-Jordan), max dQ/dV"]
    G --> V[ai_input_vector float 1×100]
    Z --> V
    V --> M[X-CUBE-AI network<br/>distilled transformer, student]
    M --> O[SoH, 0 to 1]
```

![Feature extraction slide](images/slide_feature_extraction.png)

The zero-filled segments match the training scheme on the poster: the model was trained on a random block of 3 to 5 adjacent segments with the others padded with zeros, so it accepts partial charging curves.

## 3. Firmware variants

| Folder | Date | What it does |
|---|---|---|
| `firmware/full_cycling_ai` | 22 May 2026 | Stand-alone platform: discharge → relax → charge → on-device SoH → relax, repeated. |
| `firmware/calculate_only` | 1 Jun 2026 | Hardware-in-the-loop: PC sends raw `S,idx,V,Q` samples over UART at 921600 baud; MCU preprocesses, runs the model, returns SoH plus cycle counts. Lets you choose which segments are active (`ACTIVE_FIRST_SEGMENT`, `ACTIVE_SEGMENT_COUNT`). |
| `firmware/inference_benchmark` (text extract) | 20 May 2026 | PC sends ready-made float32[100] vectors; MCU returns the prediction and the inference time measured with the DWT cycle counter. Used with `tools/stm32_inference_benchmark.py` to produce `results/stm32_inference_timing.csv`. |

## Abbreviations

| Term | Meaning |
|---|---|
| AI | Artificial intelligence |
| CCCV / CV | Constant-current constant-voltage / constant-voltage charging |
| CSV | Comma-separated values |
| DWT | Data Watchpoint and Trace unit (Cortex-M cycle counter) |
| GND | Ground |
| LCD | Liquid crystal display |
| MCU | Microcontroller unit |
| PC | Personal computer |
| SoH | State of health |
| UART / USART | (Universal) asynchronous receiver-transmitter |
