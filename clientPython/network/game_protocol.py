import struct

MAGIC = 0x53534231  # "SSB1"
MSG_INPUT_STATE = 1
MSG_SNAPSHOT = 2
MSG_PLAYER_DIED = 3

HDR_STRUCT = struct.Struct("!IHH")
HDR_SIZE = HDR_STRUCT.size

INPUT_STRUCT = struct.Struct("!IBBHff")
SNAP_HDR_STRUCT = struct.Struct("!IHH")
SHIP_STRUCT = struct.Struct("!iBBHfffffffii")
TORP_STRUCT = struct.Struct("!Iifff")
DIED_STRUCT = struct.Struct("!ii")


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


print(__file__, SHIP_STRUCT.format, SHIP_STRUCT.size)


def unpack_game_frame(buf: bytearray):
    """Attempts to extract a complete frame from buf.
    Returns (msg_type, data_dict) or None if there are not enough bytes.
    Raises ValueError if the magic number or payload length is invalid.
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
                raise ValueError(
                    f"Snapshot tronque: attendu {expected_len}, recu {len(payload)} "
                    f"(ships={ship_count}, torps={torp_count})"
                )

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
            result = (
                MSG_PLAYER_DIED,
                {
                    "victim_id": victim_id,
                    "killer_id": killer_id,
                },
            )
        else:
            result = (msg_type, {})
    finally:
        payload.release()

    del buf[:total_len]
    return result