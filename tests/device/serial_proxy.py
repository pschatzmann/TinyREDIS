#!/usr/bin/env python3
"""Forwards TCP connections to a microcontroller with the SerialServer sketch.

usage: serial_proxy.py <serial port> <tcp port> <mode>
mode: m = memory, c = SD with cache, f = SD without cache, x = delete the test
directory. The microcontroller is restarted. Needs pyserial.
"""
import selectors
import socket
import sys
import time

import serial

MAX_CONNECTIONS = 4


class Device:
    def __init__(self, port):
        self.serial = serial.Serial(port, 460800, timeout=0)
        self.data = b""
        self.serial.dtr = False
        self.serial.rts = True
        time.sleep(0.1)
        self.serial.reset_input_buffer()
        self.serial.rts = False

    def send(self, kind, connection=0, data=b""):
        for pos in range(0, max(len(data), 1), 1024):
            part = data[pos:pos + 1024]
            self.serial.write(b"\x7e" + kind + bytes([connection]) + len(part).to_bytes(2, "big") + part)

    def frames(self):
        """Provides all complete frames: other output is printed"""
        self.data += self.serial.read(65536)
        while self.data:
            start = self.data.find(b"\x7e")
            if start != 0:
                print("device:", self.data[:start] if start > 0 else self.data, flush=True)
                self.data = self.data[start:] if start > 0 else b""
                continue
            if len(self.data) < 5:
                return
            end = 5 + int.from_bytes(self.data[3:5], "big")
            if len(self.data) < end:
                return
            frame = self.data[1:2], self.data[2], self.data[5:end]
            self.data = self.data[end:]
            yield frame

    def wait(self, kind, timeout):
        end = time.time() + timeout
        while time.time() < end:
            for frame in self.frames():
                if frame[0] == kind:
                    return frame[2].decode()
            time.sleep(0.005)
        sys.exit("no answer from the device")


def main():
    device = Device(sys.argv[1])
    device.wait(b"R", 10)
    device.send(b"M", 0, b"%c%d" % (sys.argv[3].encode(), time.time()))
    result = device.wait(b"M", 120)
    print(result, flush=True)
    if not result.startswith("ok"):
        sys.exit(1)
    if sys.argv[3] == "x":
        return
    server = socket.create_server(("127.0.0.1", int(sys.argv[2])))
    selector = selectors.DefaultSelector()
    selector.register(server, selectors.EVENT_READ)
    selector.register(device.serial, selectors.EVENT_READ)
    clients = {}

    def close(number):
        sock = clients.pop(number, None)
        if sock:
            selector.unregister(sock)
            sock.close()

    status = time.time()
    while True:
        for key, _ in selector.select(1):
            if key.fileobj is server:
                sock, _ = server.accept()
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                free = [n for n in range(MAX_CONNECTIONS) if n not in clients]
                if not free:
                    sock.close()
                    continue
                clients[free[0]] = sock
                selector.register(sock, selectors.EVENT_READ, free[0])
                device.send(b"O", free[0])
            elif key.fileobj is device.serial:
                for kind, number, data in device.frames():
                    if kind == b"D" and number in clients:
                        try:
                            clients[number].sendall(data)
                        except OSError:
                            pass  # is reported by the selector
                    elif kind == b"C":
                        close(number)
                    elif kind == b"R":
                        sys.exit("the device was restarted")
                    elif kind == b"S":
                        print(data.decode(), flush=True)
            elif clients.get(key.data) is key.fileobj:
                try:
                    data = key.fileobj.recv(4096)
                except OSError:
                    data = b""
                if data:
                    device.send(b"D", key.data, data)
                else:
                    close(key.data)
                    device.send(b"C", key.data)
        if time.time() - status > 5:
            status = time.time()
            device.send(b"S")


main()
