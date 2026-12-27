"""Creation des gestionnaires PyGame-GUI avec le theme du jeu."""
from pathlib import Path
import pygame_gui

BASE_DIR = Path(__file__).resolve().parent.parent
FONT_PATH = BASE_DIR / "asset" / "fonts" / "Iceland-Regular.ttf"
THEME_PATH = Path(__file__).resolve().parent / "theme.json"


def make_manager(size):
    manager = pygame_gui.UIManager(size)
    manager.add_font_paths("iceland", str(FONT_PATH))
    manager.get_theme().load_theme(str(THEME_PATH))
    return manager