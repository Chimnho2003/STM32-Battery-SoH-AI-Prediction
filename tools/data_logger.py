# FILE: PC_Python/data_logger_5s.py
# PURPOSE:
#   - Receive full STM32 UART stream at 115200 baud.
#   - Parse: DATA: [FLAG], [V] V, [I] A, [P] W, [Q] mAh
#   - Save separate CSV files by phase flag.
#   - File name format:
#       cycle_name_YYMMDD_HHMMSS.csv
#     Example:
#       charge_260516_215609.csv
#
# Install:
#   py -m pip install pyserial

import csv
import re
import time
from datetime import datetime
from pathlib import Path

import serial

# ================= USER CONFIG AREA =================
SERIAL_PORT = "COM7"
BAUD_RATE = 115200

LOG_DIR = Path("logs")

FLUSH_EVERY_ROW = True

# Two-digit year (26):
TIME_FORMAT_FOR_FILENAME = "%y%m%d_%H%M%S"

# For a four-digit year (2026), use the line below:
# TIME_FORMAT_FOR_FILENAME = "%Y%m%d_%H%M%S"
# ====================================================


DATA_RE = re.compile(
    r"^DATA:\s*"
    r"(?P<flag>[A-Z_]+)\s*,\s*"
    r"(?P<voltage>[-+]?\d+(?:\.\d+)?)\s*V\s*,\s*"
    r"(?P<current>[-+]?\d+(?:\.\d+)?)\s*A\s*,\s*"
    r"(?P<power>[-+]?\d+(?:\.\d+)?)\s*W\s*,\s*"
    r"(?P<capacity>[-+]?\d+(?:\.\d+)?)\s*mAh\s*$"
)

SOH_RE = re.compile(
    r"SoH Prediction:\s*(?P<soh>[-+]?\d+(?:\.\d+)?)\s*%"
)

PHASE_NAME = {
    "DIS": "discharge",
    "RLX_D": "relax_post_discharge",
    "CHG": "charge",
    "AI": "ai_processing",
    "RLX_C": "relax_post_charge",
    "UNK": "unknown",
}


class BatteryLogger:
    def __init__(self, log_dir: Path):
        self.log_dir = log_dir
        self.log_dir.mkdir(parents=True, exist_ok=True)

        self.current_flag = None
        self.current_filename = None
        self.file_handler = None
        self.csv_writer = None

        self.phase_start_time = time.time()
        self.record_count = 0

        self.soh_summary_path = self.log_dir / "soh_results.csv"

        if not self.soh_summary_path.exists():
            with self.soh_summary_path.open("w", newline="", encoding="utf-8") as f:
                writer = csv.writer(f)
                writer.writerow([
                    "Timestamp",
                    "Phase",
                    "SoH (%)",
                    "RawLine",
                ])

    def _close_current_file(self):
        if self.file_handler:
            self.file_handler.flush()
            self.file_handler.close()

            print(
                f"[LOG] Closed: {self.current_filename} | "
                f"Samples: {self.record_count}"
            )

        self.file_handler = None
        self.csv_writer = None
        self.current_filename = None
        self.record_count = 0

    def _make_filename(self, flag: str) -> Path:
        """
        Build the file name as:
            phase_name_YYMMDD_HHMMSS.csv

        Example:
            charge_260516_215609.csv
            discharge_260516_215609.csv
            relax_post_discharge_260516_215609.csv
        """

        cycle_name = PHASE_NAME.get(flag, flag.lower())
        timestamp = datetime.now().strftime(TIME_FORMAT_FOR_FILENAME)

        filename = f"{cycle_name}_{timestamp}.csv"

        return self.log_dir / filename

    def _open_phase_file(self, flag: str):
        self._close_current_file()

        self.current_filename = self._make_filename(flag)

        self.file_handler = self.current_filename.open(
            "w",
            newline="",
            encoding="utf-8"
        )

        self.csv_writer = csv.writer(self.file_handler)

        self.csv_writer.writerow([
            "Time_in_phase_s",
            "Flag",
            "Voltage_V",
            "Current_A",
            "Power_W",
            "Capacity_mAh",
        ])

        self.phase_start_time = time.time()
        self.current_flag = flag
        self.record_count = 0

        print(f"\n[LOG] New phase file: {self.current_filename}")

    def process_data(
        self,
        flag: str,
        voltage: float,
        current: float,
        power: float,
        capacity_mAh: float
    ):
        if flag != self.current_flag:
            self._open_phase_file(flag)

        elapsed_time = time.time() - self.phase_start_time

        self.csv_writer.writerow([
            f"{elapsed_time:.2f}",
            flag,
            f"{voltage:.4f}",
            f"{current:.4f}",
            f"{power:.4f}",
            f"{capacity_mAh:.4f}",
        ])

        if FLUSH_EVERY_ROW:
            self.file_handler.flush()

        self.record_count += 1

        print(
            f"[{flag:5s}] "
            f"T={elapsed_time:8.2f}s | "
            f"V={voltage:8.4f} V | "
            f"I={current:8.4f} A | "
            f"P={power:8.4f} W | "
            f"Q={capacity_mAh:10.4f} mAh"
        )

    def save_soh(self, soh_line: str):
        match = SOH_RE.search(soh_line)
        soh_value = match.group("soh") if match else ""

        print("\n[AI RESULT]")
        print(soh_line)

        if self.csv_writer:
            self.csv_writer.writerow([])
            self.csv_writer.writerow(["RESULT", soh_line])
            self.file_handler.flush()

        with self.soh_summary_path.open("a", newline="", encoding="utf-8") as f:
            writer = csv.writer(f)
            writer.writerow([
                datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
                PHASE_NAME.get(self.current_flag, str(self.current_flag)),
                soh_value,
                soh_line,
            ])

    def save_error(self, err_line: str):
        print(f"[STM32 ERROR] {err_line}")

        if self.csv_writer:
            self.csv_writer.writerow([])
            self.csv_writer.writerow(["ERROR", err_line])
            self.file_handler.flush()

    def force_stop(self):
        self._close_current_file()


def parse_data_line(line: str):
    match = DATA_RE.match(line)

    if not match:
        return None

    return {
        "flag": match.group("flag"),
        "voltage": float(match.group("voltage")),
        "current": float(match.group("current")),
        "power": float(match.group("power")),
        "capacity": float(match.group("capacity")),
    }


def main():
    logger = BatteryLogger(LOG_DIR)

    try:
        ser = serial.Serial(SERIAL_PORT, BAUD_RATE, timeout=1)

    except Exception as e:
        print(f"Cannot open serial port {SERIAL_PORT}: {e}")
        return

    print(f"Listening on {SERIAL_PORT} at {BAUD_RATE} baud.")
    print(f"Saving logs to: {LOG_DIR}")

    try:
        while True:
            raw = ser.readline()

            if not raw:
                continue

            line = raw.decode("utf-8", errors="ignore").strip()

            if not line:
                continue

            parsed = parse_data_line(line)

            if parsed:
                logger.process_data(
                    flag=parsed["flag"],
                    voltage=parsed["voltage"],
                    current=parsed["current"],
                    power=parsed["power"],
                    capacity_mAh=parsed["capacity"],
                )
                continue

            if "SoH Prediction:" in line:
                logger.save_soh(line)
                continue

            if line.startswith("ER,"):
                logger.save_error(line)
                continue

            print(f"[RAW] {line}")

    except KeyboardInterrupt:
        print("\nStopped by user.")

    finally:
        ser.close()
        logger.force_stop()


if __name__ == "__main__":
    main()
