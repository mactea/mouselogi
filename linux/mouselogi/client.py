"""与按键后台（C 程序）通信。"""
import json
import socket

from . import paths


def ask(command, timeout=2):
    """向按键后台发一条命令并取得状态。未运行时抛出 OSError。"""
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.settimeout(timeout)
        connection.connect(paths.SOCKET)
        connection.sendall(command.encode() + b"\n")
        data = b""
        while chunk := connection.recv(65536):
            data += chunk
    try:
        return json.loads(data)
    except ValueError:
        raise OSError("后台没有响应") from None
