# STM32 Battery State of Health (SoH) AI Prediction

On-device State of Health (SoH) estimation for 18650 lithium-ion cells: a distilled transformer, an artificial intelligence (AI) model small enough for an edge device, runs on an STM32 microcontroller, and an automated charge/discharge platform collects the input data.

Part of the poster **"Feasibility Study of Distilled Transformer-Based SOH Estimation on Resource Constrained Edge Device"**, Electrochemical Society (ECS) meeting abstract, Digital Object Identifier (DOI): [10.1149/MA2026-016709mtgabs](https://doi.org/10.1149/MA2026-016709mtgabs) ([poster PDF](docs/ECS_Poster_MA2026-016709.pdf)).

![Platform](docs/images/platform_labeled.jpg)

## Results

| Metric | Value | Source |
|---|---|---|
| Accuracy on the public benchmark dataset | **98.13 %** (100 % − Mean Absolute Percentage Error (MAPE) 1.87 %) | Poster, student model |
| 100 714 benchmark input vectors run on the STM32 itself | MAPE 1.85 %, Mean Absolute Error (MAE) 0.0160, Root Mean Square Error (RMSE) 0.0206, R² 0.888, identical to the personal computer (PC) evaluation of the same vectors | [`results/stm32_inference_timing.csv`](results/stm32_inference_timing.csv) |
| Inference time on STM32H753 (480 MHz) | **2.85 ms per sample** (min 2.81, max 2.85) | same file, Data Watchpoint and Trace (DWT) cycle counter |
| Model size | Teacher 2172 kB (does not fit in microcontroller unit (MCU) memory) → student 132 kB | Poster, Table 1 |

The benchmark data is the public 18650 dataset of Zhu et al. (*Nat. Commun.* 13, 2261, 2022): nickel cobalt aluminium (NCA) and nickel manganese cobalt (NMC) cells. On cells cycled by this platform the predictions did **not** match the reference capacity measured with a BioLogic cycler ([slide](docs/images/slide_real_cell_soh_results.png)). The likely cause is domain shift: the low-cost charger cannot hold a stable constant current, so the voltage and incremental capacity (IC) curves differ from the laboratory training data. Domain adaptation is the planned next step.

![Prediction vs true SoH, student model](docs/images/student_model_pred_vs_true.png)

## Conference poster

[![ECS conference poster](docs/images/ecs_poster_preview.png)](docs/ECS_Poster_MA2026-016709.pdf)

*Click the image to open the full poster (PDF).*

Shu Woei Lin, Xuan Duong Cao, Hsun Yi Chen, "Feasibility Study of Distilled Transformer-Based SOH Estimation on Resource Constrained Edge Device", Electrochemical Society (ECS) Meeting Abstracts, 2026. DOI: [10.1149/MA2026-016709mtgabs](https://doi.org/10.1149/MA2026-016709mtgabs).

## My role

The project was shared work in the Advanced Materials Research Group (AMRG), National Taiwan University (NTU):

- **Shu Woei Lin**: teacher/student transformer design, knowledge distillation and training on the benchmark data.
- **Xuan-Duong Cao (me)**: the edge-device side. I designed and built the STM32 charge/discharge platform, wrote the firmware (cycling state machine, INA228 driver, on-MCU feature extraction, X-CUBE-AI deployment), the PC logging and benchmark tools, and validated the model on the MCU against the PC results.
- **Prof. Hsun-Yi Chen**: advisor.

## How it works

![System](docs/images/system_diagram.png)

*The PWM block in the diagram was planned but not used: the fan is switched on/off by a relay.*

1. **Cycle.** The STM32 switches a TP4056 charger and a fan load through relays: discharge to 2.75 V → rest 5 min → constant-current constant-voltage (CCCV) charge until the current stays below 48 mA for 10 s → rest 5 min ([standard operating procedure (SOP)](docs/images/slide_sop_cycle.png)).
2. **Measure.** An INA228 reads voltage, current, power and charge every second. Samples between 3.6 V and 4.1 V are stored as fixed-point values.
3. **Extract features on the MCU.** 3.6–4.1 V is split into ten 0.05 V segments; each gives kurtosis, skewness, median capacity, six coefficients of a degree-5 polynomial fit and the maximum dQ/dV → a 1×100 vector. Segments with too few points are zero-filled, so partial charging curves still work.
4. **Predict.** The distilled transformer (Open Neural Network Exchange (ONNX) model → X-CUBE-AI C code) returns SoH, shown on the liquid crystal display (LCD) and sent over the universal asynchronous receiver-transmitter (UART) link.

Full write-up of the deployment work: [`docs/SoH_Prediction_Report.pdf`](docs/SoH_Prediction_Report.pdf). Details, with Mermaid flowcharts taken from the code: [`docs/Operating_Flow.md`](docs/Operating_Flow.md). Pin map: [`docs/Wiring.md`](docs/Wiring.md).

| Charging | Discharging | Result |
|---|---|---|
| ![](docs/images/lcd_charging.jpg) | ![](docs/images/lcd_discharging.jpg) | ![](docs/images/lcd_soh_result.jpg) |

## More figures

| Raw data: BioLogic cycler vs this platform | Remaining challenges |
|---|---|
| ![](docs/images/slide_raw_data_biologic_vs_edge.png) | ![](docs/images/slide_remaining_challenges.png) |

| Relax phase on the LCD | Test cell |
|---|---|
| ![](docs/images/lcd_relax.jpg) | ![](docs/images/cell_2400mAh.jpg) |

## Hardware

| Part | Function |
|---|---|
| STM32 NUCLEO-H753ZI | Controller and AI inference |
| Adafruit INA228 | Voltage / current / power / coulomb counting (Inter-Integrated Circuit (I2C) bus) |
| TP4056 module | CCCV charging |
| 4-channel 5 V relay module | Switches charger and fan load |
| 5 V fan | Discharge load |
| 2004 I2C LCD | Local display |
| HC-05 | Bluetooth serial |
| 5 V direct current (DC) supply | From 110 V alternating current (AC) mains |
| Commercial 18650 cells (2400 mAh) | Test cells |

## Repository layout

```text
firmware/
  full_cycling_ai/      stand-alone platform: cycling + on-device SoH (22 May 2026)
  calculate_only/       hardware-in-the-loop: PC sends raw samples, MCU preprocesses + predicts (1 Jun 2026)
  inference_benchmark/  text extract of the timing firmware used for the 2.85 ms result (20 May 2026)
model/
  student_model.onnx    distilled student model, input float32[1,100], output SoH
tools/
  data_logger.py               splits the UART stream into per-phase comma-separated values (CSV) files
  stm32_inference_benchmark.py streams test vectors to the MCU, records prediction + cycle count
  onnx_desktop_inference.py    reference predictions on the PC with ONNX Runtime
results/
  stm32_inference_timing.csv   on-MCU predictions and timing for 100 714 test samples
docs/
  ECS_Poster_MA2026-016709.pdf   conference poster
  SoH_Prediction_Report.pdf      my internship report on the MCU deployment (June 2026)
  Operating_Flow.md, Wiring.md, images/
```

## Build and run

1. Create a NUCLEO-H753ZI project in STM32CubeIDE with the peripherals in [`firmware/README.md`](firmware/README.md).
2. Add X-CUBE-AI, import `model/student_model.onnx` as network `network`, generate code.
3. Copy `firmware/full_cycling_ai/Core` into the project, build and flash.
4. On the PC: `pip install -r tools/requirements.txt`, set the COM port in `tools/data_logger.py`, run it to record each phase.

## Notes

- The firmware was rebuilt from printouts; see [`firmware/README.md`](firmware/README.md) for what was recovered and what must be regenerated.
- The training code and the benchmark dataset are not part of this repository (co-author's work; third-party data). The trained student model is included only as the deployment artifact; credit for it belongs to the poster authors.
- Pulse Width Modulation (PWM) fan control and a TP5100 charger were tried early on but are not in the final build.
- The conference poster (`docs/ECS_Poster_MA2026-016709.pdf` and its preview image) is not covered by the [MIT License](LICENSE) of this repository; its copyright stays with its authors.

## Author

Xuan-Duong Cao, Taiwan Experience Education Program (TEEP) intern, Advanced Materials Research Group (AMRG), Department of Biomechatronics Engineering, National Taiwan University (NTU), January–June 2026. Advisor: Prof. Hsun-Yi Chen.
