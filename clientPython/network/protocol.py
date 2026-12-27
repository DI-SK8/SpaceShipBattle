import socket

from network.game_protocol import (
    MSG_AUTH_RESP,
    MSG_HOF_RESP,
    MSG_SET_STATE,
    MSG_STATS_RESP,
    STATE_GAME,
    STATE_LOBBY,
    STATE_LOGIN,
    pack_auth_req,
    pack_hof_req,
    pack_quit,
    pack_set_state,
    pack_stats_submit,
    recv_ssb1_frame,
)


def send_set_state(sock: socket.socket, state: int) -> None:
    sock.sendall(pack_set_state(state))


def send_quit(sock: socket.socket) -> None:
    sock.sendall(pack_quit())


def authenticate_on_socket(
    sock: socket.socket,
    username: str,
    password: str,
    recv_buf: bytearray,
) -> dict:
    sock.sendall(pack_auth_req(username, password))
    _, data = recv_ssb1_frame(sock, recv_buf, expected_type=MSG_AUTH_RESP)
    return data


def submit_stats_on_socket(
    sock: socket.socket,
    user_id: int,
    stats: dict,
    recv_buf: bytearray,
) -> dict:
    sock.sendall(pack_stats_submit(user_id, stats))
    _, data = recv_ssb1_frame(sock, recv_buf, expected_type=MSG_STATS_RESP)
    return data


def fetch_hall_of_fame_on_socket(
    sock: socket.socket,
    recv_buf: bytearray,
    limit: int = 10,
) -> dict:
    sock.sendall(pack_hof_req(limit=limit))
    _, data = recv_ssb1_frame(sock, recv_buf, expected_type=MSG_HOF_RESP)
    return data


def wait_state_ack(
    sock: socket.socket,
    recv_buf: bytearray,
    expected_state: int,
) -> None:
    while True:
        try:
            _, data = recv_ssb1_frame(sock, recv_buf, expected_type=MSG_SET_STATE)
        except ValueError:
            recv_buf.clear()
            raise
        if data.get("state") == expected_state:
            return

__all__ = [
    "STATE_LOGIN",
    "STATE_LOBBY",
    "STATE_GAME",
    "send_set_state",
    "send_quit",
    "authenticate_on_socket",
    "submit_stats_on_socket",
    "fetch_hall_of_fame_on_socket",
    "wait_state_ack",
]