import socket
from enum import Enum, auto
import pygame

HOST = "127.0.0.1"
PORT = 6000


class GameState(Enum):
    LOGIN = "LOGIN"
    LOBBY = "LOBBY"
    GAME = "GAME"


def handle_events(state: GameState) -> tuple[bool, GameState]:
    running = True
    for event in pygame.event.get():
        if event.type == pygame.QUIT:
            running = False
        elif event.type == pygame.KEYDOWN:
            if event.key == pygame.K_ESCAPE:
                running = False

            elif event.key == pygame.K_1:
                state = GameState.LOGIN
            elif event.key == pygame.K_2:
                state = GameState.LOBBY
            elif event.key == pygame.K_3:
                state = GameState.GAME
    return running, state


def send_state_to_server(sock: socket.socket, state: GameState) -> str:
    message = f"STATE:{state.value}\n"
    sock.sendall(message.encode("utf-8"))
    reply = sock.recv(512).decode("utf-8").strip()
    return reply


def draw(
    screen: pygame.Surface,
    font: pygame.font.Font,
    state: GameState,
    server_msg: str,
) -> None:
    screen.fill((15, 18, 30))

    labels = {
        GameState.LOGIN: "Page de LOGIN (touche 1)",
        GameState.LOBBY: "Page de LOBBY (touche 2)",
        GameState.GAME: "En JEU (touche 3)",
    }

    lines = [
        labels[state],
        f"Serveur : {server_msg}",
        "Touches : [1] LOGIN | [2] LOBBY | [3] GAME | [ECHAP] Quitter",
    ]

    y = 60
    for line in lines:
        surf = font.render(line, True, (240, 240, 240))
        screen.blit(surf, (40, y))
        y += 50

    pygame.display.flip()


def main() -> None:
    pygame.init()
    screen = pygame.display.set_mode((960, 600))
    pygame.display.set_caption("SpaceShipBattle")
    clock = pygame.time.Clock()
    font = pygame.font.SysFont("arial", 28)

    client_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server_msg = "Non connecté"

    try:
        print(f"Connexion à {HOST}:{PORT}...")
        client_socket.connect((HOST, PORT))
        print("Connecté !")

        # Optionnel : lire un éventuel message d'accueil du serveur
        client_socket.settimeout(0.5)
        try:
            welcome = client_socket.recv(512).decode("utf-8").strip()
            if welcome:
                server_msg = welcome
        except TimeoutError:
            pass
        finally:
            client_socket.settimeout(None)

        state = GameState.LOGIN
        last_sent_state: GameState | None = None

        running = True
        while running:
            dt = clock.tick(60) / 1000.0
            running, state = handle_events(state)

            if state != last_sent_state:
                server_msg = send_state_to_server(client_socket, state)
                last_sent_state = state

            draw(screen, font, state, server_msg)

    except ConnectionRefusedError:
        print("[Erreur] Connexion refusée : vérifie que le serveur C tourne et que le port est accessible.")
    finally:
        client_socket.close()
        pygame.quit()
        print("Fermeture propre du client.")


if __name__ == "__main__":
    main()