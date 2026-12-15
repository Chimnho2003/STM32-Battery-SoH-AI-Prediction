import csv
import time
from pathlib import Path

import numpy as np
import serial
from serial import SerialException


# ============================================================
# USER CONFIG
# ============================================================

NPY_INPUT_PATH = r"clean_inputs.npy"

CSV_OUTPUT_PATH = r"stm32_inference_timing.csv"

SERIAL_PORT = "COM10"
BAUD_RATE = 921600
SERIAL_TIMEOUT_SEC = 2.0
SERIAL_WRITE_TIMEOUT_SEC = 10.0

AI_INPUT_SIZE = 100

STM32_READY_TIMEOUT_SEC = 10.0
STM32_START_TIMEOUT_SEC = 10.0
STM32_RESULT_TIMEOUT_SEC = 10.0
STM32_END_TIMEOUT_SEC = 5.0

PROGRESS_EVERY_N_SAMPLES = 100

SYSTEM_CORE_CLOCK_HZ = None
HAL_SYSCLK_HZ = None
HAL_HCLK_HZ = None

# ============================================================


def read_line(ser: serial.Serial, timeout_sec: float) -> str:
    start = time.time()

    while time.time() - start < timeout_sec:
        raw = ser.readline()

        if raw:
            return raw.decode("utf-8", errors="ignore").strip()

    raise TimeoutError("Timeout waiting for STM32 response.")


def send_command(ser: serial.Serial, cmd: str):
    ser.write((cmd + "\n").encode("utf-8"))
    ser.flush()

def wait_for_stm32_ready(ser: serial.Serial):
    global SYSTEM_CORE_CLOCK_HZ
    global HAL_SYSCLK_HZ
    global HAL_HCLK_HZ

    got_ready = False
    start = time.time()

    while time.time() - start < STM32_READY_TIMEOUT_SEC:
        line = ser.readline().decode("utf-8", errors="ignore").strip()

        if not line:
            continue

        print(f"[STM32] {line}")

        if line == "STM32_INFERENCE_TIMER_READY":
            got_ready = True
            continue

        if line.startswith("SYSTEM_CORE_CLOCK,"):
            SYSTEM_CORE_CLOCK_HZ = int(line.split(",")[1])
            continue

        if line.startswith("HAL_SYSCLK,"):
            HAL_SYSCLK_HZ = int(line.split(",")[1])
            continue

        if line.startswith("HAL_HCLK,"):
            HAL_HCLK_HZ = int(line.split(",")[1])
            continue

        if line.startswith("INPUT_SIZE,"):
            continue

        if line.startswith("BYTES_PER_SAMPLE,"):
            continue

        if line.startswith("TIME_UNIT,"):
            continue

        if line.startswith("PROTOCOL,"):
            continue

        if line == "STM32_SERIAL_AI_READY":
            continue

    if not got_ready:
        print("[WARNING] STM32_INFERENCE_TIMER_READY not received.")

    if SYSTEM_CORE_CLOCK_HZ is None:
        print("[WARNING] SYSTEM_CORE_CLOCK not received from STM32.")
    else:
        print(f"[PC] SYSTEM_CORE_CLOCK_HZ = {SYSTEM_CORE_CLOCK_HZ}")

    if HAL_SYSCLK_HZ is not None:
        print(f"[PC] HAL_SYSCLK_HZ = {HAL_SYSCLK_HZ}")

    if HAL_HCLK_HZ is not None:
        print(f"[PC] HAL_HCLK_HZ = {HAL_HCLK_HZ}")

def reset_stm32_session(ser: serial.Serial):
    print("[PC] Sending RESET")
    send_command(ser, "RESET")

    start = time.time()

    while time.time() - start < 3.0:
        line = ser.readline().decode("utf-8", errors="ignore").strip()

        if not line:
            continue

        print(f"[STM32] {line}")

        if line == "RESET_DONE":
            return

        if line == "STM32_INFERENCE_TIMER_READY":
            return

    print("[WARNING] RESET_DONE not received. Sending START anyway.")


def send_start_and_wait_ready(ser: serial.Serial, n_samples: int):
    expected = f"READY,N={n_samples},INPUT_SIZE={AI_INPUT_SIZE},BYTES_PER_SAMPLE={AI_INPUT_SIZE * 4}"

    for attempt in range(1, 4):
        print(f"[PC] Sending START,{n_samples} - attempt {attempt}")
        send_command(ser, f"START,{n_samples}")

        start = time.time()

        while time.time() - start < STM32_START_TIMEOUT_SEC:
            line = ser.readline().decode("utf-8", errors="ignore").strip()

            if not line:
                continue

            print(f"[STM32] {line}")

            if line == expected:
                return

            if line.startswith("READY,N="):
                parts = line.split(",")

                try:
                    n_part = parts[1].replace("N=", "")
                    input_part = parts[2].replace("INPUT_SIZE=", "")
                    bytes_part = parts[3].replace("BYTES_PER_SAMPLE=", "")

                    received_n = int(n_part)
                    received_input_size = int(input_part)
                    received_bytes = int(bytes_part)

                except Exception as e:
                    raise RuntimeError(f"Invalid STM32 READY format: {line}") from e

                if received_n != n_samples:
                    raise RuntimeError(
                        f"Sample count mismatch. PC sent {n_samples}, STM32 received {received_n}."
                    )

                if received_input_size != AI_INPUT_SIZE:
                    raise RuntimeError(
                        f"Input size mismatch. PC={AI_INPUT_SIZE}, STM32={received_input_size}."
                    )

                if received_bytes != AI_INPUT_SIZE * 4:
                    raise RuntimeError(
                        f"Bytes/sample mismatch. PC={AI_INPUT_SIZE * 4}, STM32={received_bytes}."
                    )

                return

            if line.startswith("ERR"):
                raise RuntimeError(f"STM32 reported an error on START: {line}")

        print("[WARNING] READY not yet received from STM32.")

    raise TimeoutError("STM32 did not answer READY after START.")


def parse_result_line(line: str):
    """
    Expected:
    R,index,output_x1e6,cycles,time_ticks_0p0001ms
    """

    if not line.startswith("R,"):
        raise RuntimeError(f"Response is not a result line: {line}")

    parts = line.split(",")

    if len(parts) != 5:
        raise RuntimeError(f"Result line sai format: {line}")

    sample_index = int(parts[1])
    output_x1e6 = int(parts[2])
    cycles = int(parts[3])
    time_ticks_0p0001ms = int(parts[4])

    output_raw = output_x1e6 / 1_000_000.0
    output_percent = output_x1e6 / 10_000.0
    time_ms = time_ticks_0p0001ms * 0.0001

    return {
        "sample_index": sample_index,
        "output_raw": output_raw,
        "output_percent": output_percent,
        "cycles": cycles,
        "time_ticks_0p0001ms": time_ticks_0p0001ms,
        "time_ms": time_ms,
    }


def read_result_for_index(ser: serial.Serial, expected_index: int):
    start = time.time()

    while time.time() - start < STM32_RESULT_TIMEOUT_SEC:
        line = ser.readline().decode("utf-8", errors="ignore").strip()

        if not line:
            continue

        if line.startswith("ERR"):
            raise RuntimeError(f"STM32 reported an error: {line}")

        if line == "STM32_INFERENCE_TIMER_READY":
            continue

        if line.startswith("R,"):
            result = parse_result_line(line)

            if result["sample_index"] != expected_index:
                raise RuntimeError(
                    f"Wrong response index. Expected {expected_index}, got {result['sample_index']}."
                )

            return result

        raise RuntimeError(f"Unknown response from STM32: {line}")

    raise TimeoutError(f"Timeout waiting for result of sample {expected_index}.")


def load_input_npy():
    path = Path(NPY_INPUT_PATH)

    if not path.exists():
        raise FileNotFoundError(f"File not found: {path}")

    data = np.load(path, mmap_mode="r")

    if data.ndim != 2:
        raise ValueError(f"Input must be a 2D array. Current shape: {data.shape}")

    if data.shape[1] != AI_INPUT_SIZE:
        raise ValueError(
            f"Input must have shape (N, {AI_INPUT_SIZE}). Current shape: {data.shape}"
        )

    if data.dtype != np.float32:
        raise TypeError(
            f"Input must be float32. Current dtype: {data.dtype}. "
            "Convert the .npy file to float32 first."
        )

    print("[PC] Loaded input .npy")
    print(f"[PC] dtype: {data.dtype}")
    print(f"[PC] shape: {data.shape}")
    print(f"[PC] strides: {data.strides}")

    return data


def run_inference_timing():
    data = load_input_npy()
    n_samples = data.shape[0]

    output_path = Path(CSV_OUTPUT_PATH)
    output_path.parent.mkdir(parents=True, exist_ok=True)

    try:
        with serial.Serial(
            port=SERIAL_PORT,
            baudrate=BAUD_RATE,
            timeout=SERIAL_TIMEOUT_SEC,
            write_timeout=SERIAL_WRITE_TIMEOUT_SEC
        ) as ser:

            ser.reset_input_buffer()
            ser.reset_output_buffer()

            time.sleep(2.0)

            print("[PC] Waiting for STM32...")
            wait_for_stm32_ready(ser)

            reset_stm32_session(ser)
            send_start_and_wait_ready(ser, n_samples)

            print("[PC] Sending each float32[100] vector and reading inference time.")
            print(f"[PC] Total samples: {n_samples}")
            print(f"[PC] CSV output: {CSV_OUTPUT_PATH}")

            with open(output_path, "w", newline="", encoding="utf-8") as f:
                writer = csv.DictWriter(
                    f,
                    fieldnames=[
                        "sample_index",
                        "output_raw",
                        "output_percent",
                        "cycles",
                        "time_ticks_0p0001ms",
                        "time_ms",
                        "system_core_clock_hz",
                        "hal_sysclk_hz",
                        "hal_hclk_hz",
                    ]
                )

                writer.writeheader()

                start_all = time.time()

                for i in range(n_samples):
                    row = np.ascontiguousarray(data[i], dtype=np.float32)

                    if row.shape[0] != AI_INPUT_SIZE:
                        raise ValueError(f"Sample {i} does not have {AI_INPUT_SIZE} values.")

                    send_command(ser, f"RUN,{i}")

                    # Send exactly 400 bytes of little-endian float32 (STM32 byte order).
                    ser.write(row.tobytes(order="C"))
                    ser.flush()

                    result = read_result_for_index(ser, i)

                    writer.writerow({
                        "sample_index": result["sample_index"],
                        "output_raw": f"{result['output_raw']:.8f}",
                        "output_percent": f"{result['output_percent']:.6f}",
                        "cycles": result["cycles"],
                        "time_ticks_0p0001ms": result["time_ticks_0p0001ms"],
                        "time_ms": f"{result['time_ms']:.4f}",
                        "system_core_clock_hz": SYSTEM_CORE_CLOCK_HZ,
                        "hal_sysclk_hz": HAL_SYSCLK_HZ,
                        "hal_hclk_hz": HAL_HCLK_HZ,
                    })

                    if (i + 1) % PROGRESS_EVERY_N_SAMPLES == 0 or (i + 1) == n_samples:
                        elapsed = time.time() - start_all
                        print(f"[PC] Processed {i + 1}/{n_samples} samples. Elapsed PC time: {elapsed:.1f} s")
                        f.flush()

            print("[PC] Sending END")
            send_command(ser, "END")

            try:
                line = read_line(ser, timeout_sec=STM32_END_TIMEOUT_SEC)
                print(f"[STM32] {line}")
            except TimeoutError:
                print("[WARNING] DONE not received after END, but the CSV was saved.")

            print("[PC] Finished.")
            print(f"[PC] CSV saved: {CSV_OUTPUT_PATH}")

    except SerialException as e:
        raise SerialException(
            f"Cannot open port {SERIAL_PORT}. "
            "Check the COM port, or close Serial Monitor/PuTTY if it holds the port.\n"
            f"Error details: {e}"
        )

if __name__ == "__main__":
    run_inference_timing()