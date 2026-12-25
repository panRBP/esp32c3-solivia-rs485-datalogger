#!/usr/bin/env python3
"""Symulator falownika Delta Solivia na porcie USB-RS485.

Protokol: 19200 8N1, ramka:
  STX ENQ ADDR LEN CMD SUBCMD [DATA...] CRC_L CRC_H ETX
  CRC-16 init 0x0000, polinom 0xA001 (odbicie), liczony od ENQ przez DATA.
  LEN = 2 + liczba bajtow DATA.

Obslugiwane zapytania (stala odpowiedz):
  0x60/0x01 -> ACK, LEN=0x96 (148 B danych), Vdc/Idc/Iac/Vac/Pac/Fac wg stalych
  0x0D/0x08 -> ACK, LEN=3, DATA={42} (limit mocy 42 %)
  inne      -> NAK, LEN=2

Przyklad:
  python tools/delta_sim.py --port COM8
  python tools/delta_sim.py --port COM8 --addr 1 --p-ac 1234 --v-ac 235
  python tools/delta_sim.py --selftest
"""

import argparse
import sys
import time

try:
    import serial
except ImportError:
    serial = None

STX = 0x02
ENQ = 0x05
ACK = 0x06
NAK = 0x15
ETX = 0x03

CMD_BLOCK = 0x60
SUB_BLOCK = 0x01
CMD_POWER = 0x0D
SUB_POWER_READ = 0x08

BLOCK_DATA_LEN = 148
BLOCK_LEN_FIELD = 2 + BLOCK_DATA_LEN  # 0x96
MAX_FRAME_LEN = 7 + 150


def crc16(data: bytes) -> int:
    crc = 0x0000
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 0x0001:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc & 0xFFFF


def build_frame(frame_type: int, addr: int, cmd: int, subcmd: int,
                payload: bytes = b"") -> bytes:
    body = bytes([frame_type, addr, 2 + len(payload), cmd, subcmd]) + payload
    crc = crc16(body)
    return bytes([STX]) + body + bytes([crc & 0xFF, crc >> 8, ETX])


def make_block_payload(vdc=244, idc_x10=9, iac_x10=9, vac=239,
                       pac=210, fac_x100=5000) -> bytes:
    data = bytearray(BLOCK_DATA_LEN)

    def put_be16(offset, value):
        data[offset] = (value >> 8) & 0xFF
        data[offset + 1] = value & 0xFF

    def put_be32(offset, value):
        data[offset] = (value >> 24) & 0xFF
        data[offset + 1] = (value >> 16) & 0xFF
        data[offset + 2] = (value >> 8) & 0xFF
        data[offset + 3] = value & 0xFF

    put_be16(47, vdc)
    put_be16(49, idc_x10)
    put_be16(57, iac_x10)
    put_be16(59, vac)
    put_be16(61, pac)
    put_be16(63, fac_x100)
    put_be16(79, 29)       # energia dzienna raw 29 -> 290 Wh
    put_be16(83, 9)        # max I_AC 0.9 A
    put_be16(87, 243)      # max V_AC 243 V
    put_be16(89, 210)      # max P_AC 210 W
    put_be32(95, 398248)   # energia calkowita raw 398248 -> 39824.8 kWh
    data[116] = 0x08       # Status AC: Normal operation
    return bytes(data)


def handle_request(frame: bytes, addr_filter: int, power_pct: int, block_payload: bytes):
    """Zwraca (odpowiedz bytes lub None, opis)."""
    if len(frame) < 9 or frame[0] != STX or frame[-1] != ETX:
        return None, "bad frame length/STX/ETX"

    crc_calc = crc16(frame[1:-3])
    crc_frame = frame[-3] | (frame[-2] << 8)
    if crc_calc != crc_frame:
        return None, "bad CRC (calc %04X, frame %04X)" % (crc_calc, crc_frame)

    addr = frame[2]
    len_field = frame[3]
    cmd = frame[4]
    subcmd = frame[5]
    if len(frame) != 7 + len_field:
        return None, "LEN field does not match frame size"

    if addr_filter and addr != addr_filter:
        return None, "wrong addr %d (expected %d)" % (addr, addr_filter)

    if cmd == CMD_BLOCK and subcmd == SUB_BLOCK and len_field == 2:
        return build_frame(ACK, addr, cmd, subcmd, block_payload), "block 0x60/0x01"
    if cmd == CMD_POWER and subcmd == SUB_POWER_READ and len_field == 2:
        return build_frame(ACK, addr, cmd, subcmd, bytes([power_pct])), "power limit 0x0D/0x08"
    return build_frame(NAK, addr, cmd, subcmd), "NAK cmd 0x%02X/0x%02X" % (cmd, subcmd)


def hexs(data: bytes) -> str:
    return " ".join("%02X" % b for b in data)


def selftest() -> int:
    ok = True
    if crc16(b"123456789") != 0xBB3D:
        print("FAIL CRC test")
        ok = False

    req = bytes([STX, ENQ, 1, 2, 0x60, 0x01, 0x85, 0xFC, ETX])
    resp, desc = handle_request(req, 1, 42, make_block_payload())
    exp_tail = bytes([0x00, 0x09, 0x00, 0xEF, 0x00, 0xD2, 0x13, 0x88])
    if (resp is None or len(resp) != 7 + 0x96 or resp[0] != STX or resp[1] != ACK or
            resp[3] != 0x96 or resp[4] != 0x60 or resp[5] != 0x01 or
            resp[6 + 47:6 + 49] != bytes([0x00, 0xF4]) or
            resp[6 + 57:6 + 65] != exp_tail or resp[-1] != ETX):
        print("FAIL block response")
        ok = False
    else:
        crc = crc16(resp[1:-3])
        if crc != (resp[-3] | (resp[-2] << 8)):
            print("FAIL block response CRC")
            ok = False

    req2 = bytes([STX, ENQ, 1, 2, 0x0D, 0x08, 0x69, 0x6A, ETX])
    resp2, _ = handle_request(req2, 1, 42, make_block_payload())
    if resp2 is None or resp2[6] != 42 or resp2[3] != 3:
        print("FAIL power response")
        ok = False

    bad = bytearray(req2)
    bad[-3] ^= 0x01
    if handle_request(bytes(bad), 1, 42, make_block_payload())[0] is not None:
        print("FAIL bad CRC should be ignored")
        ok = False

    print("SELFTEST %s" % ("OK" if ok else "FAILED"))
    return 0 if ok else 1


def main() -> int:
    ap = argparse.ArgumentParser(description="Delta Solivia RS-485 simulator")
    ap.add_argument("--port", default="COM8", help="serial port of USB-RS485 adapter (default COM8)")
    ap.add_argument("--baud", type=int, default=19200)
    ap.add_argument("--addr", type=int, default=1, help="expected inverter address (0 = accept any)")
    ap.add_argument("--p-ac", type=int, default=210)
    ap.add_argument("--v-ac", type=int, default=239)
    ap.add_argument("--v-dc", type=int, default=244)
    ap.add_argument("--i-ac-x10", type=int, default=9)
    ap.add_argument("--i-dc-x10", type=int, default=9)
    ap.add_argument("--f-ac-x100", type=int, default=5000)
    ap.add_argument("--power-pct", type=int, default=42)
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        return selftest()
    if serial is None:
        print("Brak pyserial. Zainstaluj: python -m pip install pyserial")
        return 1

    block = make_block_payload(args.v_dc, args.i_dc_x10, args.i_ac_x10,
                               args.v_ac, args.p_ac, args.f_ac_x100)

    try:
        ser = serial.Serial(args.port, args.baud, bytesize=8, parity="N",
                            stopbits=1, timeout=0.05)
    except Exception as exc:
        print("Nie moge otworzyc %s: %s" % (args.port, exc))
        return 1

    print("Symulator Delty na %s, %d 8N1, addr=%d. Ctrl+C konczy." %
          (args.port, args.baud, args.addr), flush=True)

    buf = bytearray()
    count = 0
    try:
        while True:
            chunk = ser.read(256)
            if chunk:
                buf.extend(chunk)
                # pokaz surowe bajty, gdy nie pasuja do ramki (diagnostyka)
                if len(buf) > 2 * MAX_FRAME_LEN:
                    print("[%s] RX smieci: %s" % (time.strftime("%H:%M:%S"), hexs(bytes(buf))),
                          flush=True)
                    del buf[:]

            while buf:
                # szukaj STX ENQ
                start = -1
                for i in range(len(buf) - 1):
                    if buf[i] == STX and buf[i + 1] == ENQ:
                        start = i
                        break
                if start < 0:
                    # zostaw ostatni bajt, moze to STX
                    if len(buf) > 1:
                        junk = bytes(buf[:-1])
                        if junk.strip(b"\x00"):
                            print("[%s] RX poza ramka: %s" %
                                  (time.strftime("%H:%M:%S"), hexs(junk)), flush=True)
                        del buf[:-1]
                    break
                if start > 0:
                    junk = bytes(buf[:start])
                    if junk.strip(b"\x00"):
                        print("[%s] RX smieci: %s" %
                              (time.strftime("%H:%M:%S"), hexs(junk)), flush=True)
                    del buf[:start]
                if len(buf) < 4:
                    break
                len_field = buf[3]
                need = 7 + len_field
                if len_field < 2 or need > MAX_FRAME_LEN:
                    del buf[:1]
                    continue
                if len(buf) < need:
                    break
                frame = bytes(buf[:need])
                del buf[:need]
                count += 1
                resp, desc = handle_request(frame, args.addr, args.power_pct, block)
                stamp = time.strftime("%H:%M:%S")
                if resp is None:
                    print("[%s] #%d RX %s -> ignore (%s)" %
                          (stamp, count, hexs(frame), desc), flush=True)
                    continue
                print("[%s] #%d RX %s -> TX %s (%s)" %
                      (stamp, count, hexs(frame), hexs(resp), desc), flush=True)
                ser.write(resp)
                ser.flush()
            time.sleep(0.001)
    except KeyboardInterrupt:
        print("\nKoniec. Odebrano ramek: %d" % count, flush=True)
    finally:
        ser.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
