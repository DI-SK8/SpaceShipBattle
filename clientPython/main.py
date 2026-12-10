import socket
from enum import Enum
from pathlib import Path
import pygame
from states.login import LoginScreen

HOST = "127.0.0.1"
PORT = 6000

BASE_DIR = Path(__file__).resolve().parent
FONT_PATH = BASE_DIR / "asset" / "fonts" / "Iceland-Regular.ttf"
BG_PATH = BASE_DIR / "asset" / "images" / "login_bg.jpg"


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
    bg_image = pygame.image.load(BG_PATH).convert()

    login_screen = LoginScreen(title_font, ui_font, bg_image=bg_image)
    state = GameState.LOGIN
    username = ""
    server_msg = "En attente..."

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
        reply = client_socket.recv(512).decode("utf-8").strip()
        if reply:
            server_msg = reply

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

                        client_socket.sendall(f"PSEUDO:{username}\n".encode("utf-8"))
                        client_socket.recv(512)

                        client_socket.sendall(f"PASSWORD:{password}\n".encode("utf-8"))
                        client_socket.recv(512)

                        state = GameState.LOBBY
                        client_socket.sendall(f"STATE:{state.value}\n".encode("utf-8"))
                        lobby_reply = client_socket.recv(512).decode("utf-8").strip()
                        if lobby_reply:
                            server_msg = lobby_reply

            # ----UPDATE ---
            if state == GameState.LOGIN:
                login_screen.update(dt)

            # ----DRAW ---
            screen.fill((0, 0, 0))

            if state == GameState.LOGIN:
                login_screen.draw(screen, font)
            elif state == GameState.LOBBY:
                txt = font.render(f"LOBBY - {username}", True, (255, 255, 255))
                screen.blit(txt, (50, 50))

            pygame.display.flip()

    except ConnectionRefusedError:
        print("Connexion refusée : lance d'abord le serveur C sur le port 6000.")
    finally:
        client_socket.close()
        pygame.quit()


if __name__ == "__main__":
    main()