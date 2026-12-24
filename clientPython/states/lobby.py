import pygame
import math

class LobbyScreen:
    def __init__(self, title_font, ui_font, bg_image=None):
        self.title_font = title_font
        self.ui_font = ui_font

        self.bg_image = bg_image
        self._scaled_bg = None
        self._bg_size = None
        self._bg_overlay = None

        self.username = ""
        self.welcome_message = ""
        self.welcome_timer = 0.0

        self.play_button_rect = pygame.Rect(0, 0, 300, 50)

    def handle_event(self, event):
        if event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
            if self.play_button_rect.collidepoint(event.pos):
                return "START_GAME"

        elif event.type == pygame.KEYDOWN:
            if event.key in (pygame.K_RETURN, pygame.K_KP_ENTER):
                return "START_GAME"

        return None

    def update(self, dt_or_screen):
        # compatible si main.py passe dt (float) ou screen
        if isinstance(dt_or_screen, (int, float)) and self.welcome_timer > 0.0:
            self.welcome_timer = max(0.0, self.welcome_timer - dt_or_screen)
            if self.welcome_timer == 0.0:
                self.welcome_message = ""

    def draw(self, screen, font=None):
        w, h = screen.get_size()
        neon_purple = (190, 70, 255)

        # Background
        if self.bg_image is not None:
            if self._bg_size != (w, h):
                self._bg_size = (w, h)
                img_w, img_h = self.bg_image.get_size()
                scale = max(w / img_w, h / img_h)
                new_w = max(w, math.ceil(img_w * scale))
                new_h = max(h, math.ceil(img_h * scale))
                resized = pygame.transform.smoothscale(self.bg_image, (new_w, new_h))

                crop_x = (new_w - w) // 2
                crop_y = (new_h - h) // 2
                crop_rect = pygame.Rect(crop_x, crop_y, w, h)
                self._scaled_bg = resized.subsurface(crop_rect).copy()

                self._bg_overlay = pygame.Surface((w, h), pygame.SRCALPHA)
                self._bg_overlay.fill((16, 14, 26, 155))

            screen.blit(self._scaled_bg, (0, 0))
            screen.blit(self._bg_overlay, (0, 0))
        else:
            screen.fill((16, 14, 26))

        center_x = w // 2

        # info
        title_surf = self.title_font.render("LOBBY", True, neon_purple)
        title_rect = title_surf.get_rect(center=(center_x, int(h * 0.16)))
        screen.blit(title_surf, title_rect)

        player_txt = self.ui_font.render(f"Pilote : {self.username}", True, (240, 246, 255))
        player_rect = player_txt.get_rect(center=(center_x, int(h * 0.30)))
        screen.blit(player_txt, player_rect)

        # message compte cree
        if self.welcome_message:
            active_font = self.ui_font if self.ui_font is not None else font
            msg_surf = active_font.render(self.welcome_message, True, (90, 235, 150))
            msg_rect = msg_surf.get_rect(center=(center_x, int(h * 0.38)))
            screen.blit(msg_surf, msg_rect)

        # button start
        btn_w = min(300, int(w * 0.40))
        btn_h = max(46, int(h * 0.08))
        self.play_button_rect = pygame.Rect(0, 0, btn_w, btn_h)
        self.play_button_rect.center = (center_x, int(h * 0.56))

        pygame.draw.rect(screen, neon_purple, self.play_button_rect, border_radius=8)
        pygame.draw.rect(screen, (240, 200, 255), self.play_button_rect, width=2, border_radius=8)

        active_font = self.ui_font if self.ui_font is not None else font
        btn_surf = active_font.render("Lancer la partie", True, (16, 14, 26))
        btn_rect = btn_surf.get_rect(center=self.play_button_rect.center)
        screen.blit(btn_surf, btn_rect)

    def set_username(self, username):
        self.username = username

    def set_welcome_message(self, message, duration=6.0):
        self.welcome_message = message
        self.welcome_timer = duration if message else 0.0