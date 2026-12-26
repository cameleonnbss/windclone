#!/usr/bin/env python3
"""Type text into QEMU via QMP with proper ASCII->qcode mapping.

Usage:
  python3 tools/qemu/qmp-type.py <text> [socket_path]
  python3 tools/qemu/qmp-type.py --key <qcode> [socket_path]
  python3 tools/qemu/qmp-type.py --ctrl <letter> [socket_path]
"""
import socket
import json
import sys
import time

ASCII_TO_QCODE = {
    'a': 'a', 'b': 'b', 'c': 'c', 'd': 'd', 'e': 'e', 'f': 'f',
    'g': 'g', 'h': 'h', 'i': 'i', 'j': 'j', 'k': 'k', 'l': 'l',
    'm': 'm', 'n': 'n', 'o': 'o', 'p': 'p', 'q': 'q', 'r': 'r',
    's': 's', 't': 't', 'u': 'u', 'v': 'v', 'w': 'w', 'x': 'x',
    'y': 'y', 'z': 'z',
    'A': 'a', 'B': 'b', 'C': 'c', 'D': 'd', 'E': 'e', 'F': 'f',
    'G': 'g', 'H': 'h', 'I': 'i', 'J': 'j', 'K': 'k', 'L': 'l',
    'M': 'm', 'N': 'n', 'O': 'o', 'P': 'p', 'Q': 'q', 'R': 'r',
    'S': 's', 'T': 't', 'U': 'u', 'V': 'v', 'W': 'w', 'X': 'x',
    'Y': 'y', 'Z': 'z',
    '0': '0', '1': '1', '2': '2', '3': '3', '4': '4',
    '5': '5', '6': '6', '7': '7', '8': '8', '9': '9',
    ' ': 'spc', '.': 'dot', ',': 'comma', '-': 'minus',
    '=': 'equal', '/': 'slash', '\\': 'backslash',
    ';': 'semicolon', "'": 'apostrophe', '[': 'bracket_left',
    ']': 'bracket_right', '`': 'grave_accent',
}

SHIFT_CHARS = set('ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()_+{}|:"<>?~')

def qmp_connect(sock_path):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(5)
    s.connect(sock_path)
    data = s.recv(4096)
    s.sendall(json.dumps({'execute': 'qmp_capabilities'}).encode() + b'\n')
    time.sleep(0.3)
    data = s.recv(4096)
    return s

def send_key(s, qcode, delay=0.05):
    s.sendall(json.dumps({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': qcode}]}}).encode() + b'\n')
    time.sleep(delay)

def send_ctrl(s, letter, delay=0.1):
    # Send ctrl down first
    s.sendall(json.dumps({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': 'ctrl'}]}}).encode() + b'\n')
    time.sleep(0.05)
    s.sendall(json.dumps({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': 'ctrl'}, {'type': 'qcode', 'data': letter}]}}).encode() + b'\n')
    time.sleep(delay)
    # Release ctrl
    s.sendall(json.dumps({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': 'ctrl'}]}}).encode() + b'\n')
    time.sleep(0.05)

def type_text(sock_path, text, delay=0.05):
    s = qmp_connect(sock_path)
    shift_down = False
    for ch in text:
        if ch == '\n':
            send_key(s, 'ret', delay)
            continue
        if ch in SHIFT_CHARS and ch.isalpha():
            qcode = ASCII_TO_QCODE.get(ch.lower(), None)
            if qcode:
                # Send shift+letter in one command to keep shift held
                s.sendall(json.dumps({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': 'shift'}, {'type': 'qcode', 'data': qcode}]}}).encode() + b'\n')
                time.sleep(delay)
            continue
        if ch == '?':
            # Shift + slash in one command
            s.sendall(json.dumps({'execute': 'send-key', 'arguments': {'keys': [{'type': 'qcode', 'data': 'shift'}, {'type': 'qcode', 'data': 'slash'}]}}).encode() + b'\n')
            time.sleep(delay)
            continue
        qcode = ASCII_TO_QCODE.get(ch, None)
        if qcode:
            send_key(s, qcode, delay)
        else:
            print(f"WARNING: no qcode for '{ch}'", file=sys.stderr)
    s.close()

def send_single_key(sock_path, qcode):
    s = qmp_connect(sock_path)
    send_key(s, qcode, 0.1)
    s.close()

if __name__ == '__main__':
    sock = "/tmp/wc-qmp.sock"
    if '--socket' in sys.argv:
        sock = sys.argv[sys.argv.index('--socket') + 1]
    if '--key' in sys.argv:
        idx = sys.argv.index('--key')
        qcode = sys.argv[idx + 1]
        send_single_key(sock, qcode)
    elif '--ctrl' in sys.argv:
        idx = sys.argv.index('--ctrl')
        letter = sys.argv[idx + 1]
        s = qmp_connect(sock)
        send_ctrl(s, letter)
        s.close()
    else:
        text = sys.argv[1]
        type_text(sock, text)
