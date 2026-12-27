import socket
import struct

MAGIC = 0x53534231  # "SSB1"

MSG_INPUT_STATE = 1
MSG_SNAPSHOT = 2
MSG_PLAYER_DIED = 3
MSG_SET_STATE = 4
MSG_QUIT = 5
MSG_AUTH_REQ = 10
MSG_AUTH_RESP = 11
MSG_STATS_SUBMIT = 20
MSG_STATS_RESP = 21
MSG_HOF_REQ = 30
MSG_HOF_RESP = 31

MAX_FRAME_BYTES = 65536

STATE_LOGIN = 0
STATE_LOBBY = 1
STATE_GAME = 2

AUTH_STATUS_NAMES = {
    0: "AUTH_OK_LOGIN",
    1: "AUTH_OK_CREATED",
    2: "AUTH_ERR_INVALID_CREDENTIALS",
    3: "AUTH_ERR_BAD_INPUT",
    4: "AUTH_ERR_DB",
    5: "AUTH_ERR_ALREADY_LOGGED_IN",
}

STATS_STATUS_NAMES = {
    0: "STATS_OK",
    1: "STATS_ERR_INVALID",
    2: "STATS_ERR_DB",
}

HOF_STATUS_NAMES = {
    0: "HOF_OK",
    1: "HOF_ERR_DB",
}

HDR_STRUCT = struct.Struct("!IHH")
HDR_SIZE = HDR_STRUCT.size

INPUT_STRUCT = struct.Struct("!IBBHff")
SNAP_HDR_STRUCT = struct.Struct("!IHH")
SHIP_STRUCT = struct.Struct("!iBBHfffffffii")
TORP_STRUCT = struct.Struct("!Iifff")
DIED_STRUCT = struct.Struct("!ii")
STATE_STRUCT = struct.Struct("!B")
AUTH_RESP_STRUCT = struct.Struct("!BiiiB8B")
STATS_SUBMIT_STRUCT = struct.Struct("!iB8B")
STATS_RESP_STRUCT = struct.Struct("!B")
HOF_REQ_STRUCT = struct.Struct("!H")
HOF_RESP_HDR_STRUCT = struct.Struct("!BH")
HOF_ENTRY_HDR_STRUCT = struct.Struct("!iiiiiB")


def pack_input_state(seq: int, thrust: bool, fire: bool, aim_dx: float, aim_dy: float) -> bytes:
    payload = INPUT_STRUCT.pack(
        seq & 0xFFFFFFFF,
        1 if thrust else 0,
        1 if fire else 0,
        0,
        float(aim_dx),
        float(aim_dy),
    )
    return HDR_STRUCT.pack(MAGIC, MSG_INPUT_STATE, len(payload)) + payload


def pack_set_state(state: int) -> bytes:
    payload = STATE_STRUCT.pack(state & 0xFF)
    return HDR_STRUCT.pack(MAGIC, MSG_SET_STATE, len(payload)) + payload


def pack_quit() -> bytes:
    return HDR_STRUCT.pack(MAGIC, MSG_QUIT, 0)


def pack_auth_req(username: str, password: str) -> bytes:
    ub = username.encode("utf-8")
    pb = password.encode("utf-8")
    if not ub or not pb or len(ub) > 64 or len(pb) > 128:
        raise ValueError("Identifiants invalides pour SSB1")
    payload = struct.pack("!BB", len(ub), len(pb)) + ub + pb
    return HDR_STRUCT.pack(MAGIC, MSG_AUTH_REQ, len(payload)) + payload


def pack_stats_submit(user_id: int, stats: dict) -> bytes:
    payload = STATS_SUBMIT_STRUCT.pack(
        int(user_id),
        int(stats["skin_index"]) & 0xFF,
        int(stats["propulsion"]) & 0xFF,
        int(stats["inertia_control"]) & 0xFF,
        int(stats["torpedo_speed"]) & 0xFF,
        int(stats["torpedo_range"]) & 0xFF,
        int(stats["fire_rate"]) & 0xFF,
        int(stats["torpedo_power"]) & 0xFF,
        int(stats["shield_power"]) & 0xFF,
        int(stats["shield_recharge"]) & 0xFF,
    )
    return HDR_STRUCT.pack(MAGIC, MSG_STATS_SUBMIT, len(payload)) + payload


def pack_hof_req(limit: int = 10) -> bytes:
    payload = HOF_REQ_STRUCT.pack(max(1, int(limit)) & 0xFFFF)
    return HDR_STRUCT.pack(MAGIC, MSG_HOF_REQ, len(payload)) + payload


def unpack_game_frame(buf: bytearray):
    if len(buf) < HDR_SIZE:
        return None

    magic, msg_type, payload_len = HDR_STRUCT.unpack_from(buf, 0)
    if magic != MAGIC:
        raise ValueError(f"Magic invalide : {hex(magic)}")

    if payload_len > MAX_FRAME_BYTES:
        raise ValueError(f"Payload trop grand : {payload_len}")

    total_len = HDR_SIZE + payload_len
    if len(buf) < total_len:
        return None

    payload = memoryview(buf)[HDR_SIZE:total_len]
    try:
        if msg_type == MSG_SNAPSHOT:
            if len(payload) < SNAP_HDR_STRUCT.size:
                raise ValueError("Snapshot header tronque")
            tick, ship_count, torp_count = SNAP_HDR_STRUCT.unpack_from(payload, 0)
            offset = SNAP_HDR_STRUCT.size

            expected_len = (
                SNAP_HDR_STRUCT.size
                + ship_count * SHIP_STRUCT.size
                + torp_count * TORP_STRUCT.size
            )
            if len(payload) < expected_len:
                raise ValueError("Snapshot tronque")

            ships = []
            for _ in range(ship_count):
                (
                    user_id, skin_id, alive, _res,
                    x, y, vx, vy, angle, shield, max_shield, kills, deaths,
                ) = SHIP_STRUCT.unpack_from(payload, offset)
                offset += SHIP_STRUCT.size
                ships.append({
                    "user_id": user_id,
                    "skin_id": skin_id,
                    "alive": bool(alive),
                    "x": x,
                    "y": y,
                    "vx": vx,
                    "vy": vy,
                    "angle": angle,
                    "shield": shield,
                    "max_shield": max_shield,
                    "kills": kills,
                    "deaths": deaths,
                })

            torpedoes = []
            for _ in range(torp_count):
                tid, owner_id, x, y, angle = TORP_STRUCT.unpack_from(payload, offset)
                offset += TORP_STRUCT.size
                torpedoes.append({
                    "id": tid,
                    "owner_id": owner_id,
                    "x": x,
                    "y": y,
                    "angle": angle,
                })

            result = (MSG_SNAPSHOT, {"tick": tick, "ships": ships, "torpedoes": torpedoes})

        elif msg_type == MSG_PLAYER_DIED:
            if len(payload) < DIED_STRUCT.size:
                raise ValueError("PLAYER_DIED tronque")
            victim_id, killer_id = DIED_STRUCT.unpack_from(payload, 0)
            result = (MSG_PLAYER_DIED, {"victim_id": victim_id, "killer_id": killer_id})

        elif msg_type == MSG_SET_STATE:
            if len(payload) < STATE_STRUCT.size:
                raise ValueError("SET_STATE tronque")
            (state_val,) = STATE_STRUCT.unpack_from(payload, 0)
            result = (MSG_SET_STATE, {"state": state_val})

        elif msg_type == MSG_AUTH_RESP:
            if len(payload) < AUTH_RESP_STRUCT.size:
                raise ValueError("AUTH_RESP tronque")
            unpacked = AUTH_RESP_STRUCT.unpack_from(payload, 0)
            status_code, user_id, kills, deaths, skin_index = unpacked[:5]
            stats_vals = unpacked[5:]
            result = (
                MSG_AUTH_RESP,
                {
                    "status_code": status_code,
                    "status": AUTH_STATUS_NAMES.get(status_code, "UNKNOWN"),
                    "user_id": user_id,
                    "kills": kills,
                    "deaths": deaths,
                    "config": {
                        "skin_index": skin_index,
                        "propulsion": stats_vals[0],
                        "inertia_control": stats_vals[1],
                        "torpedo_speed": stats_vals[2],
                        "torpedo_range": stats_vals[3],
                        "fire_rate": stats_vals[4],
                        "torpedo_power": stats_vals[5],
                        "shield_power": stats_vals[6],
                        "shield_recharge": stats_vals[7],
                    },
                },
            )

        elif msg_type == MSG_STATS_RESP:
            if len(payload) < STATS_RESP_STRUCT.size:
                raise ValueError("STATS_RESP tronque")
            (status_code,) = STATS_RESP_STRUCT.unpack_from(payload, 0)
            result = (
                MSG_STATS_RESP,
                {
                    "status_code": status_code,
                    "status": STATS_STATUS_NAMES.get(status_code, "UNKNOWN"),
                },
            )

        elif msg_type == MSG_HOF_RESP:
            if len(payload) < HOF_RESP_HDR_STRUCT.size:
                raise ValueError("HOF_RESP tronque")
            status_code, count = HOF_RESP_HDR_STRUCT.unpack_from(payload, 0)
            offset = HOF_RESP_HDR_STRUCT.size
            entries = []
            for _ in range(count):
                if len(payload) < offset + HOF_ENTRY_HDR_STRUCT.size:
                    raise ValueError("HOF_RESP entree tronquee")
                rank, user_id, kills, deaths, best_score, name_len = HOF_ENTRY_HDR_STRUCT.unpack_from(
                    payload, offset
                )
                offset += HOF_ENTRY_HDR_STRUCT.size
                if len(payload) < offset + name_len:
                    raise ValueError("HOF_RESP pseudo tronque")
                username = bytes(payload[offset:offset + name_len]).decode("utf-8", errors="replace")
                offset += name_len
                entries.append({
                    "rank": rank,
                    "user_id": user_id,
                    "username": username,
                    "kills": kills,
                    "deaths": deaths,
                    "best_score": best_score,
                })
            result = (
                MSG_HOF_RESP,
                {
                    "status_code": status_code,
                    "status": HOF_STATUS_NAMES.get(status_code, "UNKNOWN"),
                    "entries": entries,
                },
            )

        else:
            result = (msg_type, {})
    finally:
        payload.release()

    del buf[:total_len]
    return result


def recv_ssb1_frame(sock: socket.socket, buf: bytearray, expected_type: int | None = None):
    while True:
        frame = unpack_game_frame(buf)
        if frame is not None:
            msg_type, data = frame
            if expected_type is None or msg_type == expected_type:
                return msg_type, data
            continue
        chunk = sock.recv(16384)
        if not chunk:
            raise ConnectionError("Connexion fermee par le serveur")
        buf.extend(chunk)