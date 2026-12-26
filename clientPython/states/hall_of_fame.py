import pygame


class HallOfFameScreen:
    def __init__(self, title_font, ui_font, bg_image=None):
        self.title_font = title_font
        self.ui_font = ui_font
        self.bg_image = bg_image

        self._scaled_bg = None
        self._bg_size = None
        self._bg_overlay = None
        self._last_size = None

        self.entries = []
        self.status_message = ""
        self.status_is_error = False
        self.refresh_rect = pygame.Rect(0, 0, 190, 48)
        self.back_rect = pygame.Rect(0, 0, 210, 48)

    def reset(self):
        self.entries = []
        self.status_message = ""
        self.status_is_error = False

    def set_entries(self, entries):
        self.entries = list(entries or [])
        self.status_message = ""
        self.status_is_error = False

    def set_status(self, message, is_error=False):
        self.status_message = message
        self.status_is_error = is_error

    def _layout(self, width, height):
        self._last_size = (width, height)
        cx = width // 2
        btn_y = height - 92
        self.refresh_rect = pygame.Rect(cx - 210, btn_y, 190, 48)
        self.back_rect = pygame.Rect(cx + 20, btn_y, 210, 48)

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
            if self.refresh_rect.collidepoint(event.pos):
                return "REFRESH_HOF"
            if self.back_rect.collidepoint(event.pos):
                return "BACK_LOBBY"

        elif event.type == pygame.KEYDOWN and event.key == pygame.K_ESCAPE:
            return "BACK_LOBBY"

        return None

    def update(self, dt):
        pass

    @staticmethod
    def _format_record(entry):
        if "kd_ratio" in entry and entry["kd_ratio"] is not None:
            try:
                return f"{float(entry['kd_ratio']):.2f}"
            except (TypeError, ValueError):
                pass
        return str(entry.get("best_score", 0))

    def draw(self, surface, fallback_font=None):
        w, h = surface.get_size()
        if (w, h) != self._last_size:
            self._layout(w, h)

        if self.bg_image is not None:
            if self._bg_size != (w, h):
                self._bg_size = (w, h)
                self._scaled_bg = pygame.transform.smoothscale(self.bg_image, (w, h))
                self._bg_overlay = pygame.Surface((w, h), pygame.SRCALPHA)
                self._bg_overlay.fill((10, 12, 26, 175))
            surface.blit(self._scaled_bg, (0, 0))
            surface.blit(self._bg_overlay, (0, 0))
        else:
            surface.fill((12, 16, 30))

        title_font = self.title_font or fallback_font
        ui_font = self.ui_font or fallback_font

        title = title_font.render("HALL OF FAME", True, (220, 185, 255))
        surface.blit(title, title.get_rect(center=(w // 2, 58)))

        panel_w = min(860, max(320, w - 80))
        panel_h = max(180, h - 210)
        panel = pygame.Surface((panel_w, panel_h), pygame.SRCALPHA)
        panel.fill((18, 22, 42, 210))
        panel_rect = panel.get_rect(center=(w // 2, 110 + panel_h // 2))
        surface.blit(panel, panel_rect)
        pygame.draw.rect(surface, (150, 105, 245), panel_rect, width=2, border_radius=12)

        header_y = panel_rect.y + 28
        cols = [
            ("#", panel_rect.x + 36),
            ("Pilote", panel_rect.x + 120),
            ("Kills", panel_rect.x + panel_w - 340),
            ("Morts", panel_rect.x + panel_w - 220),
            ("Ratio", panel_rect.x + panel_w - 105),
        ]
        for label, x in cols:
            lbl = ui_font.render(label, True, (185, 165, 245))
            surface.blit(lbl, (x, header_y))
        pygame.draw.line(
            surface,
            (95, 85, 155),
            (panel_rect.x + 24, header_y + 32),
            (panel_rect.right - 24, header_y + 32),
            width=1,
        )

        if self.status_message:
            col = (255, 105, 120) if self.status_is_error else (130, 240, 185)
            msg = ui_font.render(self.status_message, True, col)
            surface.blit(msg, msg.get_rect(center=panel_rect.center))
        elif not self.entries:
            msg = ui_font.render("Aucun pilote classe pour le moment.", True, (190, 200, 225))
            surface.blit(msg, msg.get_rect(center=panel_rect.center))
        else:
            row_h = 38
            max_rows = max(1, (panel_h - 85) // row_h)
            for idx, entry in enumerate(self.entries[:max_rows]):
                y = header_y + 46 + idx * row_h
                rank = entry.get("rank", idx + 1)
                if rank == 1:
                    color = (255, 215, 95)
                elif rank <= 3:
                    color = (210, 220, 235)
                else:
                    color = (235, 240, 250)

                kills = entry.get("kills", 0)
                deaths = entry.get("deaths", 0)

                surface.blit(ui_font.render(str(rank), True, color), (cols[0][1], y))
                surface.blit(ui_font.render(str(entry.get("username", "?")), True, color), (cols[1][1], y))
                surface.blit(ui_font.render(str(kills), True, (130, 240, 185)), (cols[2][1], y))
                surface.blit(ui_font.render(str(deaths), True, (255, 125, 140)), (cols[3][1], y))
                surface.blit(ui_font.render(self._format_record(entry), True, color), (cols[4][1], y))

        for rect, label, fill, border in (
            (self.refresh_rect, "Actualiser", (32, 62, 102), (110, 195, 255)),
            (self.back_rect, "Retour lobby", (125, 65, 235), (215, 175, 255)),
        ):
            pygame.draw.rect(surface, fill, rect, border_radius=8)
            pygame.draw.rect(surface, border, rect, width=2, border_radius=8)
            lbl = ui_font.render(label, True, (250, 250, 255))
            surface.blit(lbl, lbl.get_rect(center=rect.center))