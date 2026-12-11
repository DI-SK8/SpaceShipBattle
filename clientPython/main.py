import socket
from enum import Enum
from pathlib import Path
import pygame
from states.login import LoginScreen
from states.lobby import LobbyScreen
from states.game import GameScreen

HOST = "127.0.0.1"
PORT = 6000

BASE_DIR = Path(__file__).resolve().parent
FONT_PATH = BASE_DIR / "asset" / "fonts" / "Iceland-Regular.ttf"
BG_PATH_LOGIN = BASE_DIR / "asset" / "images" / "login_bg.jpg"
BG_PATH_LOBBY = BASE_DIR / "asset" / "images" / "hangar.jpg"
ASTEROID_PATH = BASE_DIR / "asset" / "images" / "asteroide_1.png"
ASTEROID_PATH_2 = BASE_DIR / "asset" / "images" / "asteroide_2.png"



class GameState(Enum):
    LOGIN = "LOGIN"
    LOBBY = "LOBBY"
    GAME = "GAME"


def main():
    #----INIT---
    pygame.init()
    pygame.font.init()
    screen = pygame.display.set_mode((1100, 700), pygame.RESIZABLE)
    pygame.display.set_caption("SpaceShipBattle") # small title of the screen
    clock = pygame.time.Clock()
    font = pygame.font.SysFont("arial", 28)

    title_font = pygame.font.Font(FONT_PATH, 48)
    ui_font = pygame.font.Font(FONT_PATH, 24)
    bg_image_login = pygame.image.load(BG_PATH_LOGIN).convert()
    bg_image_lobby = pygame.image.load(BG_PATH_LOBBY).convert()
    asteroid_image = pygame.image.load(ASTEROID_PATH).convert_alpha()
    asteroid_image_2 = pygame.image.load(ASTEROID_PATH_2).convert_alpha()


    login_screen = LoginScreen(title_font, ui_font, bg_image=bg_image_login)
    lobby_screen = LobbyScreen(title_font, ui_font, bg_image=bg_image_lobby)
    game_screen = GameScreen(title_font, ui_font, screen_size=screen.get_size(), asteroide_image=[asteroid_image,asteroid_image_2])

    state = GameState.LOGIN


    client_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)

    try:
        client_socket.connect((HOST, PORT))

        # msg of welcom from the serv
        client_socket.settimeout(0.5)
        try:
            welcome = client_socket.recv(512).decode("utf-8").strip()
            if welcome:
                server_msg = welcome
        except TimeoutError:
            pass
        finally:
            client_socket.settimeout(None)

        # send the state to the server
        client_socket.sendall(f"STATE:{state.value}\n".encode("utf-8"))

        running = True
        while running:
            dt = clock.tick(60) / 1000.0

            # --- EVENT ---
            for event in pygame.event.get():
                if event.type == pygame.QUIT:
                    running = False
                elif state == GameState.LOGIN:
                    submitted = login_screen.handle_event(event)
                    if submitted:
                        username, password = submitted
                        lobby_screen.set_username(username)

                        client_socket.sendall(f"LOGIN:{username}:{password}\n".encode("utf-8"))
                        login_reply = client_socket.recv(512).decode("utf-8").strip()
                        if login_reply:
                            server_msg = login_reply

                        state = GameState.LOBBY
                        client_socket.sendall(f"STATE:{state.value}\n".encode("utf-8"))
                        lobby_reply = client_socket.recv(512).decode("utf-8").strip()
                        if lobby_reply:
                            server_msg = lobby_reply


                elif state == GameState.LOBBY:
                    action = lobby_screen.handle_event(event)
                    if action == "START_GAME":
                        state = GameState.GAME
                        client_socket.sendall(f"STATE:{state.value}\n".encode("utf-8"))
                        game_reply = client_socket.recv(512).decode("utf-8").strip()
                        if game_reply:
                            server_msg = game_reply

            # ----UPDATE ---

            if state == GameState.LOGIN:
                login_screen.update(dt)
            elif state == GameState.LOBBY:
                lobby_screen.update(dt)
            elif state == GameState.GAME:
                game_screen.update(dt, screen.get_size())

            # ----DRAW ---
            screen.fill((0, 0, 0))

            if state == GameState.LOGIN:
                login_screen.draw(screen, font)
            elif state == GameState.LOBBY:
                lobby_screen.draw(screen, font)
            elif state == GameState.GAME:
                game_screen.draw(screen, font)

            pygame.display.flip()

    except ConnectionRefusedError:
        print("Connexion refusée : lance d'abord le serveur C sur le port 6000.")
    finally:
        client_socket.close()
        pygame.quit()


if __name__ == "__main__":
    main()