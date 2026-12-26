from pathlib import Path
import pygame


def load_ship_frames(ships_dir: Path) -> list[pygame.Surface]:
    frames = []
    for i in range(1, 17):
        path = ships_dir / f"center-re-r{i}.png"
        if not path.exists():
            raise FileNotFoundError(f"Sprite manquant : {path}")
        frames.append(pygame.image.load(path).convert_alpha())
    return frames