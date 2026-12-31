#!/usr/bin/env python3
"""模拟 FOC 电机板串口固件的脚本（用于联调 FOC_CTRL 上位机）。

用法：
    python tools/mock_motor.py --port COM8 --baud 115200
    python tools/mock_motor.py --selftest

依赖：pip install pyserial

功能：
- 实现 14 字节协议帧（AA | CMD | DATA[10] | CHK | 55，校验为 Byte0~11 累加和低 8 位）
- 响应 0x01 写数据 / 0x02 读数据 / 0x03 启动 / 0x04 停止 / 0x05 模式设置
  / 0x09 状态上报 / 0x0A 力矩 / 0x0B 速度 / 0x0C 位置 / 0x0F 校准
- 0x0F 校准会模拟“校准中 -> 空闲 + 校准标志置位”的过程（耗时由 --cal-time 指定）
- 数据显示与真实固件默认值一致：母线 6.7 V、最大电流 10 A、极对数 7 等
"""

import argparse
import math
import struct
import sys
import time

HEADER = 0xAA
FOOTER = 0x55
FRAME_LEN = 14

CMD_WRITE_DATA = 0x01
CMD_READ_DATA = 0x02
CMD_MOTOR_START = 0x03
CMD_MOTOR_STOP = 0x04
CMD_MODE_SET = 0x05
CMD_INTERFACE_MODE_SET = 0x06
CMD_CANID_SET = 0x07
CMD_ZERO_SET = 0x08
CMD_STATUS_REPORT = 0x09
CMD_TORQUE_CONTROL = 0x0A
CMD_SPEED_CONTROL = 0x0B
CMD_POSITION_CONTROL = 0x0C
CMD_MOTION_CONTROL = 0x0D
CMD_ZERO_SET_CURRENT = 0x0E
CMD_MOTOR_CALIBRATE = 0x0F

DATA_ID_U_TARGET = 0x10
DATA_ID_U_CURRENT = 0x11
DATA_ID_V_TARGET = 0x12
DATA_ID_V_CURRENT = 0x13
DATA_ID_W_TARGET = 0x14
DATA_ID_W_CURRENT = 0x15
DATA_ID_SPEED_TARGET = 0x16
DATA_ID_SPEED_CURRENT = 0x17
DATA_ID_Q_VOLTAGE_TARGET = 0x18
DATA_ID_Q_VOLTAGE_CURRENT = 0x19
DATA_ID_D_VOLTAGE_TARGET = 0x1A
DATA_ID_D_VOLTAGE_CURRENT = 0x1B
DATA_ID_MAX_CURRENT_LIMIT = 0x1C
DATA_ID_BUS_VOLTAGE = 0x1D
DATA_ID_POLE_PAIRS = 0x1E
DATA_ID_ELECTRICAL_ANGLE_TARGET = 0x1F
DATA_ID_ELECTRICAL_ANGLE_CURRENT = 0x20
DATA_ID_MECHANICAL_ANGLE_TARGET = 0x21
DATA_ID_MECHANICAL_ANGLE_CURRENT = 0x22
DATA_ID_CONTROL_MODE = 0x23
DATA_ID_INTERFACE_MODE = 0x24
DATA_ID_MOTOR_STATE = 0x25
DATA_ID_TORQUE_PID_KP = 0x26
DATA_ID_TORQUE_PID_KI = 0x27
DATA_ID_TORQUE_PID_KD = 0x28
DATA_ID_SPEED_PID_KP = 0x29
DATA_ID_SPEED_PID_KI = 0x2A
DATA_ID_SPEED_PID_KD = 0x2B
DATA_ID_POSITION_PID_KP = 0x2C
DATA_ID_POSITION_PID_KI = 0x2D
DATA_ID_POSITION_PID_KD = 0x2E
DATA_ID_TORQUE_LOOP_TIME = 0x2F
DATA_ID_CAN_ID = 0x30
DATA_ID_MECHANICAL_ZERO_POS = 0x31
DATA_ID_HALL_X_OFFSET = 0x32
DATA_ID_HALL_Y_OFFSET = 0x33
DATA_ID_HALL_CALIBRATED = 0x34
DATA_ID_SPEED_LOOP_TIME = 0x35
DATA_ID_POSITION_LOOP_TIME = 0x36

MOTOR_STATE_IDLE = 0
MOTOR_STATE_CALIBRATING = 1
MOTOR_STATE_WORKING = 2


def build_frame(cmd, data=b""):
    payload = bytes(data)[:10].ljust(10, b"\x00")
    body = bytes([HEADER, cmd & 0xFF]) + payload
    return body + bytes([sum(body) & 0xFF, FOOTER])


def frame_is_valid(frame):
    return (len(frame) == FRAME_LEN and frame[0] == HEADER and frame[13] == FOOTER
            and (sum(frame[:12]) & 0xFF) == frame[12])


class MotorSim:
    """协议层模拟器，便于独立单元测试。"""

    def __init__(self, cal_time=3.0, clock=time.monotonic):
        self.clock = clock
        self.cal_time = cal_time
        self.cal_end = 0.0
        self.last_tick = clock()

        # 可读写参数
        self.bus_voltage = 6.7
        self.max_current = 10.0
        self.pole_pairs = 7
        self.mech_zero = 0.0
        self.mech_angle = 123.4
        self.elec_angle = 456.7
        self.hall_x = 2048
        self.hall_y = 2001
        self.can_id = 1
        self.pid = {DATA_ID_TORQUE_PID_KP: 0.0, DATA_ID_TORQUE_PID_KI: 0.0,
                    DATA_ID_TORQUE_PID_KD: 0.0, DATA_ID_SPEED_PID_KP: 0.0,
                    DATA_ID_SPEED_PID_KI: 0.0, DATA_ID_SPEED_PID_KD: 0.0,
                    DATA_ID_POSITION_PID_KP: 0.0, DATA_ID_POSITION_PID_KI: 0.0,
                    DATA_ID_POSITION_PID_KD: 0.0}
        self.control_mode = 0
        self.interface_mode = 0
        self.state = MOTOR_STATE_IDLE
        self.calibrated = 0
        self.q_voltage_target = 0.0
        self.d_voltage_target = 0.0
        self.speed_target = 0.0
        self.target_current_ma = 0
        self.target_speed_rpm = 0
        self.target_pos_deg = 0.0

    def _tick(self):
        now = self.clock()
        dt = max(0.0, now - self.last_tick)
        self.last_tick = now
        if self.state == MOTOR_STATE_WORKING:
            self.mech_angle = (self.mech_angle + self.target_speed_rpm * 6.0 * dt) % 360.0
            self.elec_angle = (self.mech_angle * self.pole_pairs) % 360.0
        return now

    def _read_value(self, data_id):
        if data_id == DATA_ID_BUS_VOLTAGE:
            return struct.pack("<f", self.bus_voltage)
        if data_id == DATA_ID_MAX_CURRENT_LIMIT:
            return struct.pack("<f", self.max_current)
        if data_id == DATA_ID_POLE_PAIRS:
            return bytes([self.pole_pairs])
        if data_id == DATA_ID_CONTROL_MODE:
            return bytes([self.control_mode])
        if data_id == DATA_ID_INTERFACE_MODE:
            return bytes([self.interface_mode])
        if data_id == DATA_ID_MOTOR_STATE:
            return bytes([self.state])
        if data_id == DATA_ID_HALL_X_OFFSET:
            return struct.pack("<H", self.hall_x)
        if data_id == DATA_ID_HALL_Y_OFFSET:
            return struct.pack("<H", self.hall_y)
        if data_id == DATA_ID_HALL_CALIBRATED:
            return bytes([self.calibrated])
        if data_id == DATA_ID_MECHANICAL_ZERO_POS:
            return struct.pack("<f", self.mech_zero)
        if data_id == DATA_ID_MECHANICAL_ANGLE_CURRENT:
            return struct.pack("<f", self.mech_angle)
        if data_id == DATA_ID_ELECTRICAL_ANGLE_CURRENT:
            return struct.pack("<f", self.elec_angle)
        if data_id in (DATA_ID_SPEED_TARGET, DATA_ID_SPEED_CURRENT):
            return struct.pack("<f", float(self.target_speed_rpm if data_id == DATA_ID_SPEED_TARGET else self.target_speed_rpm))
        if data_id == DATA_ID_CAN_ID:
            return struct.pack("<I", self.can_id)
        if data_id in (DATA_ID_Q_VOLTAGE_TARGET, DATA_ID_D_VOLTAGE_TARGET):
            return struct.pack("<f", self.q_voltage_target if data_id == DATA_ID_Q_VOLTAGE_TARGET else self.d_voltage_target)
        if data_id in (DATA_ID_TORQUE_LOOP_TIME, DATA_ID_SPEED_LOOP_TIME, DATA_ID_POSITION_LOOP_TIME):
            return struct.pack("<I", 0)
        if data_id in self.pid:
            return struct.pack("<f", self.pid[data_id])
        if data_id == DATA_ID_ELECTRICAL_ANGLE_TARGET:
            return struct.pack("<f", self.elec_angle)
        if data_id == DATA_ID_MECHANICAL_ANGLE_TARGET:
            return struct.pack("<f", self.mech_angle)
        return struct.pack("<f", 0.0)

    def handle(self, frame):
        if not frame_is_valid(frame):
            return None
        now = self._tick()
        cmd = frame[1]
        data = frame[2:12]

        if cmd == CMD_READ_DATA:
            data_id = data[0]
            if data_id == DATA_ID_MOTOR_STATE and self.state == MOTOR_STATE_CALIBRATING:
                if now >= self.cal_end:
                    self.state = MOTOR_STATE_IDLE
                    self.calibrated = 1
                    self.hall_x = 2035
                    self.hall_y = 2012
            value = self._read_value(data_id).ljust(4, b"\x00")[:4]
            return build_frame(CMD_READ_DATA, bytes([data_id]) + value + b"\x00" * 5)

        if cmd == CMD_WRITE_DATA:
            data_id = data[0]
            value_bytes = bytes(data[1:5])
            value = struct.unpack("<f", value_bytes)[0]
            if data_id == DATA_ID_MAX_CURRENT_LIMIT:
                self.max_current = value
            elif data_id == DATA_ID_BUS_VOLTAGE:
                self.bus_voltage = value
            elif data_id == DATA_ID_POLE_PAIRS:
                self.pole_pairs = int(value) & 0xFF
            elif data_id == DATA_ID_CONTROL_MODE:
                self.control_mode = int(value) & 0xFF
            elif data_id == DATA_ID_INTERFACE_MODE:
                self.interface_mode = int(value) & 0xFF
            elif data_id == DATA_ID_MECHANICAL_ZERO_POS:
                self.mech_zero = value
            elif data_id == DATA_ID_CAN_ID:
                if int(value) <= 0x7F:
                    self.can_id = int(value)
            elif data_id == DATA_ID_Q_VOLTAGE_TARGET:
                self.q_voltage_target = value
            elif data_id == DATA_ID_D_VOLTAGE_TARGET:
                self.d_voltage_target = value
            elif data_id in self.pid:
                self.pid[data_id] = value
            return build_frame(CMD_WRITE_DATA, bytes([data_id]) + value_bytes + b"\x00" * 5)

        if cmd == CMD_MOTOR_START:
            self.state = MOTOR_STATE_WORKING
            return build_frame(CMD_MOTOR_START, bytes([0, self.state]) + b"\x00" * 8)

        if cmd == CMD_MOTOR_STOP:
            self.state = MOTOR_STATE_IDLE
            self.target_speed_rpm = 0
            return build_frame(CMD_MOTOR_STOP, bytes([0, self.state]) + b"\x00" * 8)

        if cmd == CMD_MODE_SET:
            self.control_mode = data[0]
            return build_frame(CMD_MODE_SET, bytes([0, self.control_mode]) + b"\x00" * 8)

        if cmd == CMD_STATUS_REPORT:
            if self.state == MOTOR_STATE_WORKING:
                angle = math.radians(self.mech_angle * self.pole_pairs)
                amp = self.target_current_ma
                iu = int(amp * math.sin(angle))
                iv = int(amp * math.sin(angle - 2 * math.pi / 3))
                iw = -(iu + iv)
                speed = int(self.target_speed_rpm)
            else:
                iu = iv = iw = 0
                speed = 0
            pos_01deg = int((self.mech_angle % 360.0) * 10)
            payload = struct.pack("<hhhhh", iu, iv, iw, speed, pos_01deg)
            return build_frame(CMD_STATUS_REPORT, payload)

        if cmd == CMD_TORQUE_CONTROL:
            self.target_current_ma = struct.unpack("<h", bytes(data[0:2]))[0]
            return build_frame(CMD_TORQUE_CONTROL, b"\x00" * 10)

        if cmd == CMD_SPEED_CONTROL:
            self.target_speed_rpm = struct.unpack("<h", bytes(data[0:2]))[0]
            return build_frame(CMD_SPEED_CONTROL, b"\x00" * 10)

        if cmd == CMD_POSITION_CONTROL:
            self.target_pos_deg = struct.unpack("<h", bytes(data[0:2]))[0] / 10.0
            return build_frame(CMD_POSITION_CONTROL, b"\x00" * 10)

        if cmd == CMD_MOTOR_CALIBRATE:
            self.state = MOTOR_STATE_CALIBRATING
            self.calibrated = 0
            self.cal_end = now + self.cal_time
            return build_frame(CMD_MOTOR_CALIBRATE, bytes([0, self.state]) + b"\x00" * 8)

        return build_frame(cmd, b"\x00" * 10)


def serve(port, baud, sim):
    try:
        import serial
    except ImportError:
        print("需要 pyserial：pip install pyserial", file=sys.stderr)
        return 2

    with serial.Serial(port, baud, timeout=0.05) as ser:
        print(f"模拟电机已启动：{port} @ {baud}，Ctrl+C 退出")
        buf = b""
        try:
            while True:
                chunk = ser.read(ser.in_waiting or 1)
                if chunk:
                    buf += chunk
                while buf:
                    idx = buf.find(bytes([HEADER]))
                    if idx < 0:
                        buf = b""
                        break
                    if idx > 0:
                        buf = buf[idx:]
                    if len(buf) < FRAME_LEN:
                        break
                    frame = buf[:FRAME_LEN]
                    if not frame_is_valid(frame):
                        buf = buf[1:]
                        continue
                    buf = buf[FRAME_LEN:]
                    resp = sim.handle(frame)
                    if resp:
                        ser.write(resp)
                        ser.flush()
                        print(f"RX: {frame.hex(' ').upper()}\nTX: {resp.hex(' ').upper()}")
        except KeyboardInterrupt:
            print("\n已退出")


def selftest():
    now = [100.0]
    sim = MotorSim(cal_time=2.0, clock=lambda: now[0])
    assert build_frame(CMD_READ_DATA, bytes([0x25])).hex(" ").upper() == \
        "AA 02 25 00 00 00 00 00 00 00 00 00 D1 55"
    assert build_frame(CMD_MOTOR_CALIBRATE).hex(" ").upper() == \
        "AA 0F 00 00 00 00 00 00 00 00 00 00 B9 55"

    # 读母线电压 float 6.7
    resp = sim.handle(bytes.fromhex("AA 02 1D 00 00 00 00 00 00 00 00 00 C9 55"))
    assert frame_is_valid(resp) and resp[1] == CMD_READ_DATA and resp[2] == 0x1D
    assert abs(struct.unpack("<f", bytes(resp[3:7]))[0] - 6.7) < 1e-4

    # 写最大电流 2.5A 并读回
    write_frame = build_frame(CMD_WRITE_DATA, bytes([0x1C]) + struct.pack("<f", 2.5) + b"\x00" * 5)
    assert write_frame.hex(" ").upper() == "AA 01 1C 00 00 20 40 00 00 00 00 00 27 55"
    resp = sim.handle(write_frame)
    assert frame_is_valid(resp) and abs(struct.unpack("<f", bytes(resp[3:7]))[0] - 2.5) < 1e-4
    resp = sim.handle(build_frame(CMD_READ_DATA, bytes([0x1C])))
    assert abs(struct.unpack("<f", bytes(resp[3:7]))[0] - 2.5) < 1e-4

    # 模式设置/启动/速度控制/状态上报/停止
    resp = sim.handle(build_frame(CMD_MODE_SET, bytes([1])))
    assert resp[1] == CMD_MODE_SET and resp[2] == 0 and resp[3] == 1
    sim.handle(build_frame(CMD_MOTOR_START))
    assert sim.state == MOTOR_STATE_WORKING
    sim.handle(build_frame(CMD_SPEED_CONTROL, struct.pack("<h", 1500) + b"\x00" * 8))
    now[0] += 1.0
    sim.handle(build_frame(CMD_TORQUE_CONTROL, struct.pack("<h", 1000) + b"\x00" * 8))
    resp = sim.handle(build_frame(CMD_STATUS_REPORT))
    assert resp[1] == CMD_STATUS_REPORT
    iu, iv, iw, speed, pos = struct.unpack("<hhhhh", bytes(resp[2:12]))
    assert speed == 1500 and iu + iv + iw == 0 and pos >= 0
    sim.handle(build_frame(CMD_MOTOR_STOP))
    assert sim.state == MOTOR_STATE_IDLE

    # 校准流程：应答 state=1，时间到后读 0x25 变 0，0x34 变 1
    resp = sim.handle(build_frame(CMD_MOTOR_CALIBRATE))
    assert resp[1] == CMD_MOTOR_CALIBRATE and resp[2] == 0 and resp[3] == MOTOR_STATE_CALIBRATING
    resp = sim.handle(build_frame(CMD_READ_DATA, bytes([0x25])))
    assert resp[3] == MOTOR_STATE_CALIBRATING
    now[0] += 2.5
    resp = sim.handle(build_frame(CMD_READ_DATA, bytes([0x25])))
    assert resp[3] == MOTOR_STATE_IDLE
    resp = sim.handle(build_frame(CMD_READ_DATA, bytes([0x34])))
    assert resp[3] == 1

    # 未实现命令返回全 0 数据区应答
    resp = sim.handle(build_frame(0x07, bytes([0x12])))
    assert frame_is_valid(resp) and resp[1] == 0x07 and resp[2:12] == b"\x00" * 10

    # 损坏帧不响应
    bad = bytearray(build_frame(CMD_STATUS_REPORT))
    bad[12] ^= 0xFF
    assert sim.handle(bytes(bad)) is None
    print("mock_motor selftest: PASS")


def main():
    parser = argparse.ArgumentParser(description="FOC 电机协议模拟器")
    parser.add_argument("--port", help="串口号，如 COM8")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--cal-time", type=float, default=3.0, help="模拟校准耗时（秒）")
    parser.add_argument("--selftest", action="store_true", help="运行内置协议自测")
    args = parser.parse_args()

    if args.selftest:
        selftest()
        return 0
    if not args.port:
        parser.print_help()
        return 2
    serve(args.port, args.baud, MotorSim(cal_time=args.cal_time))
    return 0


if __name__ == "__main__":
    sys.exit(main())
