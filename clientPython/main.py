from enum import Enum
from pathlib import Path
import socket
import pygame
from network.protocol import (
    authenticate_on_socket,
    fetch_hall_of_fame_on_socket,
    submit_stats_on_socket,
)
from states.login import LoginScreen
from states.lobby import LobbyScreen
from states.hall_of_fame import HallOfFameScreen
from states.game import GameScreen
from utils.assets import load_ship_frames

HOST = "127.0.0.1"
PORT = 6000

BASE_DIR = Path(__file__).resolve().parent
FONT_PATH = BASE_DIR / "asset" / "fonts" / "Iceland-Regular.ttf"
BG_PATH_LOGIN = BASE_DIR / "asset" / "images" / "login_bg.jpg"
BG_PATH_LOBBY = BASE_DIR / "asset" / "images" / "hangar.jpg"
SHIPS_DIR = BASE_DIR / "asset" / "ships"
ASTEROID_PATH = BASE_DIR / "asset" / "images" / "asteroide_1.png"
ASTEROID_PATH_2 = BASE_DIR / "asset" / "images" / "asteroide_2.png"


class GameState(Enum):
    LOGIN = "LOGIN"
    LOBBY = "LOBBY"
    HALL_OF_FAME = "HALL_OF_FAME"
    GAME = "GAME"


AUTH_ERROR_LABELS = {
    "AUTH_ERR_INVALID_CREDENTIALS": "Mot de passe ou pseudo incorrect.",
    "AUTH_ERR_BAD_INPUT": "Pseudo ou mot de passe invalide.",
    "AUTH_ERR_DB": "Erreur base de donnees cote serveur.",
}


def _connect_client():
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(5.0)
    try:
        sock.connect((HOST, PORT))
        try:
            sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        except OSError:
            pass
        return sock
    except OSError:
        sock.close()
        return None


def _sync_player_names(game_screen, player_names):
    if hasattr(game_screen, "set_player_names"):
        game_screen.set_player_names(player_names)
    else:
        game_screen.player_names = dict(player_names)


def _load_hall_of_fame(
    client_socket,
    hof_screen,
    limit=10,
    current_user_id=None,
    lobby_screen=None,
    player_names=None,
    game_screen=None,
):
    if client_socket is None:
        hof_screen.set_status("Connexion serveur indisponible.", is_error=True)
        return False
    try:
        resp = fetch_hall_of_fame_on_socket(client_socket, limit=limit)
        if resp.get("status") == "HOF_OK":
            entries = resp.get("entries", [])
            hof_screen.set_entries(entries)

            if player_names is not None:
                for entry in entries:
                    uid = entry.get("user_id")
                    uname = entry.get("username")
                    if uid is not None and isinstance(uname, str) and uname.strip():
                        player_names[int(uid)] = uname.strip()
                if game_screen is not None:
                    _sync_player_names(game_screen, player_names)

            if current_user_id is not None and lobby_screen is not None:
                for entry in entries:
                    if entry.get("user_id") == current_user_id:
                        lobby_screen.set_record(
                            entry.get("kills", 0),
                            entry.get("deaths", 0),
                        )
                        break
            return True
        hof_screen.set_status(resp.get("status", "Erreur Hall of Fame"), is_error=True)
        return False
    except (OSError, ValueError) as exc:
        hof_screen.set_status(f"Erreur reseau : {exc}", is_error=True)
        return False


def _set_socket_blocking(sock, blocking: bool, timeout: float = 5.0):
    if sock is None:
        return
    try:
        sock.setblocking(blocking)
        if blocking:
            sock.settimeout(timeout)
    except OSError:
        pass


def _drain_state_game_ack(sock, buf: bytearray):
    """Reads only 'STATE:GAME' if present, whilst retaining any subsequent binary bytes."""
    if sock is None:
        return
    sock.settimeout(0.5)
    marker = b"STATE:GAME\n"
    try:
        while len(buf) < len(marker):
            chunk = sock.recv(512)
            if not chunk:
                break
            buf.extend(chunk)
            if marker in buf:
                idx = buf.index(marker)
                del buf[: idx + len(marker)]
                break
    except TimeoutError:
        pass
    except OSError:
        pass


def main():
    pygame.init()
    pygame.font.init()
    screen = pygame.display.set_mode((1100, 700), pygame.RESIZABLE)
    pygame.display.set_caption("SpaceShipBattle")
    clock = pygame.time.Clock()
    font = pygame.font.SysFont("arial", 28)

    title_font = pygame.font.Font(FONT_PATH, 48)
    ui_font = pygame.font.Font(FONT_PATH, 24)
    bg_image_login = pygame.image.load(BG_PATH_LOGIN).convert()
    bg_image_lobby = pygame.image.load(BG_PATH_LOBBY).convert()
    asteroid_image = pygame.image.load(ASTEROID_PATH).convert_alpha()
    asteroid_image_2 = pygame.image.load(ASTEROID_PATH_2).convert_alpha()

    ship_frames = load_ship_frames(SHIPS_DIR)

    login_screen = LoginScreen(title_font, ui_font, bg_image=bg_image_login)
    lobby_screen = LobbyScreen(
        title_font,
        ui_font,
        bg_image=bg_image_lobby,
        ship_frames=ship_frames,
    )
    hof_screen = HallOfFameScreen(title_font, ui_font, bg_image=bg_image_lobby)
    game_screen = GameScreen(
        title_font,
        ui_font,
        screen_size=screen.get_size(),
        asteroide_image=[asteroid_image, asteroid_image_2],
        ship_frames=ship_frames,
    )

    state = GameState.LOGIN
    user_id = None
    server_msg = ""
    player_names = {}

    client_socket = _connect_client()
    if client_socket is None:
        server_msg = f"Serveur indisponible ({HOST}:{PORT})."
        login_screen.set_status(server_msg, is_error=True)

    try:
        running = True
        while running:
            dt = clock.tick(60) / 1000.0
            current_fps = clock.get_fps()

            for event in pygame.event.get():
                if event.type == pygame.QUIT:
                    running = False
                    if client_socket is not None:
                        try:
                            _set_socket_blocking(client_socket, True, 1.0)
                            client_socket.sendall(b"QUIT\n")
                        except OSError:
                            pass

                elif state == GameState.LOGIN:
                    submitted = login_screen.handle_event(event)
                    if submitted:
                        username, password = submitted
                        if client_socket is None:
                            client_socket = _connect_client()

                        if client_socket is None:
                            server_msg = f"Connexion impossible au serveur ({HOST}:{PORT})."
                            login_screen.set_status(server_msg, is_error=True)
                            continue

                        try:
                            _set_socket_blocking(client_socket, True, 5.0)
                            resp = authenticate_on_socket(client_socket, username, password)
                            status = resp.get("status", "")

                            if status in ("AUTH_OK_LOGIN", "AUTH_OK_CREATED"):
                                user_id = resp.get("user_id")
                                player_names.clear()
                                if user_id is not None:
                                    player_names[int(user_id)] = username
                                _sync_player_names(game_screen, player_names)

                                lobby_screen.reset()
                                hof_screen.reset()
                                lobby_screen.set_username(username)

                                config = resp.get("config")
                                if isinstance(config, dict):
                                    lobby_screen.set_stats(
                                        config,
                                        skin_index=config.get("skin_index", 0),
                                    )

                                if status == "AUTH_OK_CREATED":
                                    lobby_screen.set_welcome_message("Compte cree ! Bienvenue dans le lobby.")
                                else:
                                    lobby_screen.set_welcome_message("")
                                login_screen.clear_status()
                                server_msg = f"Connecte (#{user_id}) - {status}"

                                state = GameState.LOBBY
                                client_socket.sendall(f"STATE:{state.value}\n".encode("utf-8"))
                                client_socket.settimeout(0.5)
                                try:
                                    lobby_reply = client_socket.recv(512).decode("utf-8").strip()
                                    if lobby_reply:
                                        server_msg = lobby_reply
                                except TimeoutError:
                                    pass
                                finally:
                                    client_socket.settimeout(5.0)
                            else:
                                server_msg = AUTH_ERROR_LABELS.get(
                                    status,
                                    f"Echec auth : {status or 'reponse invalide'}",
                                )
                                login_screen.set_status(server_msg, is_error=True)
                                print(server_msg)
                        except (OSError, ValueError) as exc:
                            server_msg = f"Erreur reseau : {exc}"
                            login_screen.set_status(server_msg, is_error=True)
                            print(server_msg)
                            client_socket.close()
                            client_socket = None

                elif state == GameState.LOBBY:
                    action = lobby_screen.handle_event(event)
                    if isinstance(action, tuple) and action[0] == "SUBMIT_STATS":
                        _, stats_payload = action
                        if client_socket is not None:
                            try:
                                _set_socket_blocking(client_socket, True, 5.0)
                                reply = submit_stats_on_socket(client_socket, user_id, stats_payload)
                                if reply.get("status") == "STATS_OK":
                                    lobby_screen.set_stats(stats_payload, skin_index=stats_payload["skin_index"])
                                    lobby_screen.set_status("Configuration enregistree.", is_error=False)
                                else:
                                    lobby_screen.set_status(reply.get("status", "Erreur stats"), is_error=True)
                            except (OSError, ValueError) as exc:
                                lobby_screen.set_status(f"Erreur reseau : {exc}", is_error=True)
                    elif action == "HALL_OF_FAME":
                        _set_socket_blocking(client_socket, True, 5.0)
                        _load_hall_of_fame(
                            client_socket,
                            hof_screen,
                            limit=10,
                            current_user_id=user_id,
                            lobby_screen=lobby_screen,
                            player_names=player_names,
                            game_screen=game_screen,
                        )
                        state = GameState.HALL_OF_FAME
                    elif action == "LOGOUT":
                        user_id = None
                        server_msg = ""
                        player_names.clear()
                        _sync_player_names(game_screen, player_names)
                        lobby_screen.reset()
                        hof_screen.reset()
                        login_screen.reset(clear_username=True)
                        state = GameState.LOGIN
                        if client_socket is not None:
                            try:
                                _set_socket_blocking(client_socket, True, 2.0)
                                client_socket.sendall(b"STATE:LOGIN\n")
                            except OSError:
                                pass
                    elif action == "START_GAME":
                        game_screen.reset_match(user_id)
                        _sync_player_names(game_screen, player_names)
                        state = GameState.GAME
                        if client_socket is not None:
                            try:
                                _set_socket_blocking(client_socket, True, 5.0)
                                client_socket.sendall(b"STATE:GAME\n")
                                _drain_state_game_ack(client_socket, game_screen.recv_buf)
                                client_socket.setblocking(False)
                            except OSError as exc:
                                server_msg = f"Erreur reseau : {exc}"
                                game_screen.status_message = server_msg
                                print(server_msg)

                elif state == GameState.HALL_OF_FAME:
                    action = hof_screen.handle_event(event)
                    if action == "REFRESH_HOF":
                        if client_socket is not None:
                            _set_socket_blocking(client_socket, True, 5.0)
                        _load_hall_of_fame(
                            client_socket,
                            hof_screen,
                            limit=10,
                            current_user_id=user_id,
                            lobby_screen=lobby_screen,
                            player_names=player_names,
                            game_screen=game_screen,
                        )
                    elif action == "BACK_LOBBY":
                        state = GameState.LOBBY

                elif state == GameState.GAME:
                    game_action = game_screen.handle_event(event)
                    if game_action == "LEAVE_GAME":
                        game_screen._flush_send_buf(client_socket)
                        _set_socket_blocking(client_socket, True, 2.0)
                        if client_socket is not None:
                            try:
                                client_socket.sendall(b"STATE:LOBBY\n")
                            except OSError:
                                pass
                        state = GameState.LOBBY

            if state == GameState.LOGIN:
                login_screen.update(dt)
            elif state == GameState.LOBBY:
                lobby_screen.update(dt)
            elif state == GameState.HALL_OF_FAME:
                hof_screen.update(dt)
            elif state == GameState.GAME:
                game_action = game_screen.update(
                    dt,
                    screen.get_size(),
                    sock=client_socket,
                    fps=current_fps,
                )
                if game_action in ("LEAVE_GAME", "PLAYER_DIED", "DISCONNECTED"):
                    if game_action != "DISCONNECTED":
                        game_screen._flush_send_buf(client_socket)
                        _set_socket_blocking(client_socket, True, 5.0)
                        if client_socket is not None:
                            try:
                                client_socket.sendall(b"STATE:LOBBY\n")
                            except OSError:
                                pass
                    if game_action == "PLAYER_DIED":
                        _load_hall_of_fame(
                            client_socket,
                            hof_screen,
                            limit=10,
                            current_user_id=user_id,
                            lobby_screen=lobby_screen,
                            player_names=player_names,
                            game_screen=game_screen,
                        )
                        mk, md = game_screen.last_death_match_stats or game_screen._last_match_stats
                        killer_id = (game_screen.last_death_info or {}).get("killer_id", -1)
                        killer_name = player_names.get(int(killer_id)) if killer_id and killer_id > 0 else None
                        cause = f"elimine par {killer_name}" if killer_name else "autodestruction / sortie"
                        lobby_screen.set_status(
                            f"Vaisseau detruit ({cause}) — Kills partie: {mk}, Morts partie: {md}.",
                            is_error=True,
                        )
                    elif game_action == "DISCONNECTED":
                        lobby_screen.set_status(
                            game_screen.status_message or "Connexion perdue avec le serveur.",
                            is_error=True,
                        )
                        if client_socket is not None:
                            try:
                                client_socket.close()
                            except OSError:
                                pass
                            client_socket = None
                    state = GameState.LOBBY

            screen.fill((0, 0, 0))

            if state == GameState.LOGIN:
                login_screen.draw(screen, font)
            elif state == GameState.LOBBY:
                lobby_screen.draw(screen, font)
            elif state == GameState.HALL_OF_FAME:
                hof_screen.draw(screen, font)
            elif state == GameState.GAME:
                game_screen.draw(screen, font)

            pygame.display.flip()

    except ConnectionRefusedError:
        print(f"Connexion refusee : lance d'abord le serveur C sur le port {PORT}.")
    finally:
        if client_socket is not None:
            try:
                client_socket.close()
            except OSError:
                pass
        pygame.quit()


if __name__ == "__main__":
    main()