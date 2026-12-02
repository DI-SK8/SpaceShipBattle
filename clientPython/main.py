import socket

HOST = '127.0.0.1'
PORT = 6000


def main():
    #   socket ipv4
    client_socket = socket.socket(socket.AF_INET, socket.SOCK_STREAM)

    try:
        print(f"Tentative de connexion au serveur sur {HOST}:{PORT}...")
        # Connexion au serveur
        client_socket.connect((HOST, PORT))
        print("Connexion établie avec succès !\n")

        # 3. Lecture du message de bienvenue envoyé par le serveur
        welcome_msg = client_socket.recv(512).decode('utf-8')
        print(f"Serveur : {welcome_msg}")

        # 4. Boucle d'interaction
        while True:
            # Saisir un message dans la console Windows
            message = input("Moi (Python) > ")

            if not message:
                continue

            # Envoyer le message au serveur (converti en octets / bytes)
            client_socket.sendall(message.encode('utf-8'))

            # Si on envoie "exit", le serveur va répondre "OK" et fermer la connexion
            if message == "exit":
                response = client_socket.recv(512).decode('utf-8')
                print(f"Serveur : {response}")
                break

            # Recevoir la réponse (l'écho) du serveur
            response = client_socket.recv(512).decode('utf-8')
            print(f"Serveur : {response}")

    except ConnectionRefusedError:
        print("\n[Erreur] Impossible de se connecter. Assure-toi que :")
        print("1. Ton serveur en C est bien lancé dans la VM.")
        print("2. La règle de redirection de port (port 6000) est active dans VirtualBox.")
    finally:
        client_socket.close()
        print("Fermeture du client.")


if __name__ == "__main__":
    main()