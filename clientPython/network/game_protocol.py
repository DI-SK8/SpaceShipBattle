import struct

MAGIC = 0x53534231  # "SSB1"
MSG_INPUT_STATE = 1
MSG_SNAPSHOT = 2
MSG_PLAYER_DIED = 3

HDR_STRUCT = struct.Struct("!IHH")
HDR_SIZE = HDR_STRUCT.size  # 8 octets

INPUT_STRUCT = struct.Struct("!IBBHff")
SNAP_HDR_STRUCT = struct.Struct("!IHH")
SHIP_STRUCT = struct.Struct("!iBBHffffffii")
TORP_STRUCT = struct.Struct("!Iiff")
DIED_STRUCT = struct.Struct("!iiii")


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


def unpack_game_frame(buf: bytearray):
    """Attempts to extract a complete frame from buf.
    Returns (msg_type, data_dict) or None if there are not enough bytes.
    Raise a ValueError if the magic number is invalid.
    """
    if len(buf) < HDR_SIZE:
        return None

    magic, msg_type, payload_len = HDR_STRUCT.unpack_from(buf, 0)
    if magic != MAGIC:
        raise ValueError(f"Magic invalide : {hex(magic)}")

    total_len = HDR_SIZE + payload_len
    if len(buf) < total_len:
        return None

    payload = memoryview(buf)[HDR_SIZE:total_len]

    if msg_type == MSG_SNAPSHOT:
        tick, ship_count, torp_count = SNAP_HDR_STRUCT.unpack_from(payload, 0)
        offset = SNAP_HDR_STRUCT.size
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

        del buf[:total_len]
        return MSG_SNAPSHOT, {"tick": tick, "ships": ships, "torpedoes": torpedoes}

    if msg_type == MSG_PLAYER_DIED:
        victim_id, killer_id, wins, losses = DIED_STRUCT.unpack_from(payload, 0)
        del buf[:total_len]
        return MSG_PLAYER_DIED, {
            "victim_id": victim_id,
            "killer_id": killer_id,
            "wins": wins,
            "losses": losses,
        }

    del buf[:total_len]
    return msg_type, {}