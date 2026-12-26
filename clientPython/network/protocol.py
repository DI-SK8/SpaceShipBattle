import json
import socket
import struct

MAX_FRAME_BYTES = 65536


def send_frame(sock: socket.socket, payload: dict) -> None:
    data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    if len(data) > MAX_FRAME_BYTES:
        raise ValueError(f"Trame trop grande : {len(data)} octets")
    sock.sendall(struct.pack("!I", len(data)) + data)


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("Connexion fermee par le serveur")
        buf.extend(chunk)
    return bytes(buf)


def recv_frame(sock: socket.socket) -> dict:
    (length,) = struct.unpack("!I", recv_exact(sock, 4))
    if length <= 0 or length > MAX_FRAME_BYTES:
        raise ValueError(f"Taille de trame invalide : {length}")
    data = recv_exact(sock, length)
    return json.loads(data.decode("utf-8"))


def authenticate_on_socket(sock: socket.socket, username: str, password: str) -> dict:
    send_frame(sock, {
        "type": "AUTH_REQ",
        "username": username,
        "password": password,
    })
    return recv_frame(sock)


def submit_stats_on_socket(sock: socket.socket, user_id: int, stats: dict) -> dict:
    send_frame(sock, {
        "type": "STATS_SUBMIT",
        "user_id": user_id,
        "propulsion": stats["propulsion"],
        "inertia_control": stats["inertia_control"],
        "torpedo_speed": stats["torpedo_speed"],
        "torpedo_range": stats["torpedo_range"],
        "fire_rate": stats["fire_rate"],
        "torpedo_power": stats["torpedo_power"],
        "shield_power": stats["shield_power"],
        "shield_recharge": stats["shield_recharge"],
        "skin_index": stats["skin_index"],
    })
    return recv_frame(sock)


def fetch_hall_of_fame_on_socket(sock: socket.socket, limit: int = 10) -> dict:
    send_frame(sock, {
        "type": "HOF_REQ",
        "limit": limit,
    })
    return recv_frame(sock)


def submit_match_result_on_socket(sock: socket.socket, won: bool, score: int) -> dict:
    send_frame(sock, {
        "type": "MATCH_RESULT",
        "won": 1 if won else 0,
        "score": int(score),
    })
    return recv_frame(sock)