import pygame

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
        self.prev_ship_rect = pygame.Rect(0, 0, 44, 44)
        self.next_ship_rect = pygame.Rect(0, 0, 44, 44)

        self.stat_inc_rects = {}
        self.stat_dec_rects = {}

        self.submit_stats_rect = pygame.Rect(0, 0, 210, 48)
        self.start_game_rect = pygame.Rect(0, 0, 210, 48)
        self.hof_rect = pygame.Rect(0, 0, 190, 48)
        self.logout_rect = pygame.Rect(0, 0, 190, 48)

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
        cx = width // 2

        self.ship_box_rect = pygame.Rect(cx - 75, 165, 150, 150)
        self.prev_ship_rect = pygame.Rect(self.ship_box_rect.left - 62, self.ship_box_rect.centery - 22, 44, 44)
        self.next_ship_rect = pygame.Rect(self.ship_box_rect.right + 18, self.ship_box_rect.centery - 22, 44, 44)

        count = len(SHIP_STAT_DEFS)
        col_w = min(124, max(86, (width - 120) // count))
        total_w = col_w * count
        start_x = cx - total_w // 2
        base_y = 415

        self.stat_inc_rects.clear()
        self.stat_dec_rects.clear()

        for i, (key, _) in enumerate(SHIP_STAT_DEFS):
            col_cx = start_x + i * col_w + col_w // 2
            self.stat_inc_rects[key] = pygame.Rect(col_cx - 20, base_y - 38, 40, 28)
            self.stat_dec_rects[key] = pygame.Rect(col_cx - 20, base_y + 38, 40, 28)

        btn_y = height - 125
        gap = 18
        widths = [210, 210, 185, 185]
        btn_total = sum(widths) + gap * (len(widths) - 1)
        bx = cx - btn_total // 2

        self.submit_stats_rect = pygame.Rect(bx, btn_y, widths[0], 48)
        bx += widths[0] + gap
        self.start_game_rect = pygame.Rect(bx, btn_y, widths[1], 48)
        bx += widths[1] + gap
        self.hof_rect = pygame.Rect(bx, btn_y, widths[2], 48)
        bx += widths[2] + gap
        self.logout_rect = pygame.Rect(bx, btn_y, widths[3], 48)

    def handle_event(self, event):
        if event.type == pygame.VIDEORESIZE:
            self._layout(event.w, event.h)
            return None

        if event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
            surface = pygame.display.get_surface()
            if surface is not None:
                w, h = surface.get_size()
                if (w, h) != self._last_size:
                    self._layout(w, h)
            pos = event.pos

            if self.prev_ship_rect.collidepoint(pos):
                self.skin_index = (self.skin_index - 1) % SHIP_SKIN_COUNT
                return None

            if self.next_ship_rect.collidepoint(pos):
                self.skin_index = (self.skin_index + 1) % SHIP_SKIN_COUNT
                return None

            for key, _ in SHIP_STAT_DEFS:
                if self.stat_inc_rects[key].collidepoint(pos):
                    if self.stats[key] < MAX_STAT_VALUE and self.points_left() > 0:
                        self.stats[key] += 1
                        self.clear_status()
                    return None
                if self.stat_dec_rects[key].collidepoint(pos):
                    if self.stats[key] > MIN_STAT_VALUE:
                        self.stats[key] -= 1
                        self.clear_status()
                    return None

            if self.submit_stats_rect.collidepoint(pos):
                rem = self.points_left()
                if rem > 0:
                    self.set_status(
                        f"Il te reste {rem} point{'s' if rem > 1 else ''} a repartir avant de valider.",
                        is_error=True,
                    )
                    return None
                if rem < 0:
                    self.set_status(
                        "Tu depasses le budget de 24 points autorises.",
                        is_error=True,
                    )
                    return None
                return ("SUBMIT_STATS", self.get_stats_payload())

            if self.start_game_rect.collidepoint(pos):
                return "START_GAME"

            if self.hof_rect.collidepoint(pos):
                return "HALL_OF_FAME"

            if self.logout_rect.collidepoint(pos):
                return "LOGOUT"

        return None

    def update(self, dt):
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

        for rect, label in ((self.prev_ship_rect, "<"), (self.next_ship_rect, ">")):
            pygame.draw.rect(surface, (36, 26, 62), rect, border_radius=6)
            pygame.draw.rect(surface, (165, 110, 255), rect, width=2, border_radius=6)
            lbl = ui_font.render(label, True, (245, 240, 255))
            surface.blit(lbl, lbl.get_rect(center=rect.center))

        rem = self.points_left()
        rem_color = (120, 240, 175) if rem == 0 else (255, 210, 110)
        rem_surf = ui_font.render(f"Points restants : {rem} / {TOTAL_STAT_POINTS}", True, rem_color)
        surface.blit(rem_surf, rem_surf.get_rect(center=(w // 2, 348)))

        for key, label in SHIP_STAT_DEFS:
            inc_r = self.stat_inc_rects[key]
            dec_r = self.stat_dec_rects[key]
            val = self.stats[key]

            pygame.draw.rect(surface, (36, 28, 66), inc_r, border_radius=5)
            pygame.draw.rect(surface, (150, 105, 245), inc_r, width=1, border_radius=5)
            inc_lbl = ui_font.render("^", True, (235, 225, 255))
            surface.blit(inc_lbl, inc_lbl.get_rect(center=inc_r.center))

            val_surf = ui_font.render(str(val), True, (250, 252, 255))
            surface.blit(val_surf, val_surf.get_rect(center=(inc_r.centerx, 415)))

            pygame.draw.rect(surface, (36, 28, 66), dec_r, border_radius=5)
            pygame.draw.rect(surface, (150, 105, 245), dec_r, width=1, border_radius=5)
            dec_lbl = ui_font.render("v", True, (235, 225, 255))
            surface.blit(dec_lbl, dec_lbl.get_rect(center=dec_r.center))

            name_surf = ui_font.render(label, True, (215, 222, 245))
            surface.blit(name_surf, name_surf.get_rect(center=(inc_r.centerx, 492)))

        buttons = [
            (self.submit_stats_rect, "Valider stats", (32, 62, 102), (110, 195, 255)),
            (self.start_game_rect, "Lancer la partie", (125, 65, 235), (215, 175, 255)),
            (self.hof_rect, "Hall of Fame", (44, 48, 78), (155, 175, 235)),
            (self.logout_rect, "Deconnexion", (95, 34, 52), (245, 115, 145)),
        ]
        for rect, text, fill, border in buttons:
            pygame.draw.rect(surface, fill, rect, border_radius=8)
            pygame.draw.rect(surface, border, rect, width=2, border_radius=8)
            lbl = ui_font.render(text, True, (250, 250, 255))
            surface.blit(lbl, lbl.get_rect(center=rect.center))

        msg = self.status_message or self.welcome_message
        if msg:
            col = (255, 105, 120) if self.status_message and self.status_is_error else (130, 240, 185)
            msg_surf = ui_font.render(msg, True, col)
            surface.blit(msg_surf, msg_surf.get_rect(center=(w // 2, self.logout_rect.bottom + 34)))