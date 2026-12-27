import pygame
import pygame_gui

from utils.ui import make_manager

TOTAL_STAT_POINTS = 24
MIN_STAT_VALUE = 1
MAX_STAT_VALUE = 5
DEFAULT_STAT_VALUE = 3
SHIP_SKIN_COUNT = 16

SHIP_STAT_DEFS = [
    ("propulsion", "Prop."),
    ("inertia_control", "Inertie"),
    ("torpedo_speed", "Vit. torp."),
    ("torpedo_range", "Portee"),
    ("fire_rate", "Cadence"),
    ("torpedo_power", "Puiss. tir"),
    ("shield_power", "Bouclier"),
    ("shield_recharge", "Recharge"),
]


class LobbyScreen:
    def __init__(self, title_font, ui_font, bg_image=None, ship_frames=None):
        self.title_font = title_font
        self.ui_font = ui_font
        self.bg_image = bg_image
        self.ship_frames = ship_frames or []

        self._scaled_bg = None
        self._bg_overlay = None
        self._bg_size = None
        self._last_size = None

        self.username = ""
        self.kills = 0
        self.deaths = 0
        self.welcome_message = ""
        self.welcome_timer = 0.0
        self.status_message = ""
        self.status_is_error = False

        self.stats = {key: DEFAULT_STAT_VALUE for key, _ in SHIP_STAT_DEFS}
        self.skin_index = 0

        self.ship_box_rect = pygame.Rect(0, 0, 150, 150)

        self.manager = make_manager((1100, 700))
        self.prev_button = self._button("<")
        self.next_button = self._button(">")
        self.stat_inc_buttons = {key: self._button("+") for key, _ in SHIP_STAT_DEFS}
        self.stat_dec_buttons = {key: self._button("-") for key, _ in SHIP_STAT_DEFS}
        self.submit_button = self._button("Valider stats", "#submit_button")
        self.start_button = self._button("Lancer la partie", "#start_button")
        self.hof_button = self._button("Hall of Fame")
        self.logout_button = self._button("Deconnexion")
        self.quit_button = self._button("Quitter", "#quit_button")

    def _button(self, text, object_id=None):
        return pygame_gui.elements.UIButton(
            pygame.Rect(0, 0, 100, 40), text, manager=self.manager, object_id=object_id
        )

    @staticmethod
    def _place(button, x, y, width, height):
        button.set_dimensions((width, height))
        button.set_position((x, y))

    def reset(self):
        self.username = ""
        self.kills = 0
        self.deaths = 0
        self.welcome_message = ""
        self.welcome_timer = 0.0
        self.status_message = ""
        self.status_is_error = False
        self.stats = {key: DEFAULT_STAT_VALUE for key, _ in SHIP_STAT_DEFS}
        self.skin_index = 0

    def set_username(self, username):
        self.username = username

    def set_record(self, kills, deaths):
        self.kills = int(kills)
        self.deaths = int(deaths)

    def set_welcome_message(self, message, duration=4.0):
        self.welcome_message = message
        self.welcome_timer = duration if message else 0.0

    def set_status(self, message, is_error=False):
        self.status_message = message
        self.status_is_error = is_error

    def clear_status(self):
        self.status_message = ""
        self.status_is_error = False

    def set_stats(self, stats_dict, skin_index=None):
        if isinstance(stats_dict, dict):
            for key, _ in SHIP_STAT_DEFS:
                if key in stats_dict:
                    val = int(stats_dict[key])
                    self.stats[key] = max(MIN_STAT_VALUE, min(MAX_STAT_VALUE, val))
        if skin_index is not None:
            self.skin_index = int(skin_index) % SHIP_SKIN_COUNT

    def points_used(self):
        return sum(self.stats.values())

    def points_left(self):
        return TOTAL_STAT_POINTS - self.points_used()

    def get_stats_payload(self):
        payload = {key: self.stats[key] for key, _ in SHIP_STAT_DEFS}
        payload["skin_index"] = self.skin_index
        return payload

    def _layout(self, width, height):
        self._last_size = (width, height)
        self.manager.set_window_resolution((width, height))
        cx = width // 2

        self.ship_box_rect = pygame.Rect(cx - 75, 165, 150, 150)
        arrow_y = self.ship_box_rect.centery - 22
        self._place(self.prev_button, self.ship_box_rect.left - 62, arrow_y, 44, 44)
        self._place(self.next_button, self.ship_box_rect.right + 18, arrow_y, 44, 44)

        count = len(SHIP_STAT_DEFS)
        col_w = min(124, max(86, (width - 120) // count))
        start_x = cx - col_w * count // 2
        base_y = 415
        for i, (key, _) in enumerate(SHIP_STAT_DEFS):
            col_cx = start_x + i * col_w + col_w // 2
            self._place(self.stat_inc_buttons[key], col_cx - 20, base_y - 46, 40, 32)
            self._place(self.stat_dec_buttons[key], col_cx - 20, base_y + 24, 40, 32)

        buttons = (self.submit_button, self.start_button, self.hof_button,
                   self.logout_button, self.quit_button)
        widths = (180, 200, 170, 170, 130)
        gap = 14
        total = sum(widths) + gap * (len(widths) - 1)
        scale = min(1.0, (width - 20) / total)
        bx = cx - int(total * scale) // 2
        for button, base_w in zip(buttons, widths):
            self._place(button, bx, height - 125, int(base_w * scale), 48)
            bx += int((base_w + gap) * scale)

    def handle_event(self, event):
        self.manager.process_events(event)
        if event.type != pygame_gui.UI_BUTTON_PRESSED:
            return None
        element = event.ui_element

        if element == self.prev_button:
            self.skin_index = (self.skin_index - 1) % SHIP_SKIN_COUNT
        elif element == self.next_button:
            self.skin_index = (self.skin_index + 1) % SHIP_SKIN_COUNT

        for key, _ in SHIP_STAT_DEFS:
            if element == self.stat_inc_buttons[key]:
                if self.stats[key] < MAX_STAT_VALUE and self.points_left() > 0:
                    self.stats[key] += 1
                    self.clear_status()
            elif element == self.stat_dec_buttons[key]:
                if self.stats[key] > MIN_STAT_VALUE:
                    self.stats[key] -= 1
                    self.clear_status()

        if element == self.submit_button:
            rem = self.points_left()
            if rem > 0:
                self.set_status(
                    f"Il te reste {rem} point{'s' if rem > 1 else ''} a repartir avant de valider.",
                    is_error=True,
                )
            elif rem < 0:
                self.set_status("Tu depasses le budget de 24 points autorises.", is_error=True)
            else:
                return ("SUBMIT_STATS", self.get_stats_payload())
        elif element == self.start_button:
            return "START_GAME"
        elif element == self.hof_button:
            return "HALL_OF_FAME"
        elif element == self.logout_button:
            return "LOGOUT"
        elif element == self.quit_button:
            return "QUIT"
        return None

    def update(self, dt):
        self.manager.update(dt)
        if self.welcome_timer > 0.0:
            self.welcome_timer = max(0.0, self.welcome_timer - dt)
            if self.welcome_timer == 0.0:
                self.welcome_message = ""

    def draw(self, surface, fallback_font=None):
        w, h = surface.get_size()
        if (w, h) != self._last_size:
            self._layout(w, h)

        if self.bg_image is not None:
            if self._bg_size != (w, h):
                self._bg_size = (w, h)
                self._scaled_bg = pygame.transform.smoothscale(self.bg_image, (w, h))
                self._bg_overlay = pygame.Surface((w, h), pygame.SRCALPHA)
                self._bg_overlay.fill((10, 12, 26, 155))
            surface.blit(self._scaled_bg, (0, 0))
            surface.blit(self._bg_overlay, (0, 0))
        else:
            surface.fill((12, 16, 30))

        title_font = self.title_font or fallback_font
        ui_font = self.ui_font or fallback_font

        title = title_font.render("LOBBY", True, (220, 185, 255))
        surface.blit(title, title.get_rect(center=(w // 2, 54)))

        pilot_txt = f"Pilote : {self.username or '---'}   |   Kills : {self.kills}   Morts : {self.deaths}"
        pilot_surf = ui_font.render(pilot_txt, True, (225, 232, 250))
        surface.blit(pilot_surf, pilot_surf.get_rect(center=(w // 2, 108)))

        halo = pygame.Surface((self.ship_box_rect.w, self.ship_box_rect.h), pygame.SRCALPHA)
        pygame.draw.circle(halo, (130, 75, 225, 95), (halo.get_width() // 2, halo.get_height() // 2), 68)
        surface.blit(halo, self.ship_box_rect.topleft)
        pygame.draw.rect(surface, (165, 110, 255), self.ship_box_rect, width=2, border_radius=10)

        if self.ship_frames:
            frame = self.ship_frames[self.skin_index % len(self.ship_frames)]
            scaled = pygame.transform.smoothscale(frame, (112, 112))
            surface.blit(scaled, scaled.get_rect(center=self.ship_box_rect.center))

        rem = self.points_left()
        rem_color = (120, 240, 175) if rem == 0 else (255, 210, 110)
        rem_surf = ui_font.render(f"Points restants : {rem} / {TOTAL_STAT_POINTS}", True, rem_color)
        surface.blit(rem_surf, rem_surf.get_rect(center=(w // 2, 348)))

        for key, label in SHIP_STAT_DEFS:
            center_x = self.stat_inc_buttons[key].rect.centerx
            val_surf = ui_font.render(str(self.stats[key]), True, (250, 252, 255))
            surface.blit(val_surf, val_surf.get_rect(center=(center_x, 415)))
            name_surf = ui_font.render(label, True, (215, 222, 245))
            surface.blit(name_surf, name_surf.get_rect(center=(center_x, 492)))

        self.manager.draw_ui(surface)

        msg = self.status_message or self.welcome_message
        if msg:
            col = (255, 105, 120) if self.status_message and self.status_is_error else (130, 240, 185)
            msg_surf = ui_font.render(msg, True, col)
            surface.blit(msg_surf, msg_surf.get_rect(center=(w // 2, self.quit_button.rect.bottom + 34)))