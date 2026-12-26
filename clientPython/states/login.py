import pygame
import math

class LoginScreen:

    def __init__(self, title_font, ui_font, bg_image=None): #special method that initaliz all the variable
        self.title_font = title_font
        self.ui_font = ui_font

        self.bg_image = bg_image
        self._scaled_bg = None
        self._bg_size = None
        self._bg_overlay = None

        self.username = ""
        self.password = ""
        self.active_field = "username"

        self.status_message = ""
        self.status_is_error = True

        self.cursor_timer = 0.0
        self.show_cursor = True

        self.username_rect = pygame.Rect(0, 0, 300, 45)
        self.password_rect = pygame.Rect(0, 0, 300, 45)
        self.button_rect = pygame.Rect(0, 0, 300, 50)

    def reset(self, clear_username=False):
        if clear_username:
            self.username = ""
        self.password = ""
        self.active_field = "username"
        self.cursor_timer = 0.0
        self.show_cursor = True
        self.clear_status()

    def set_status(self, message, is_error=True):
        self.status_message = message
        self.status_is_error = is_error

    def clear_status(self):
        self.status_message = ""

    def handle_event(self, event):
        if event.type == pygame.MOUSEBUTTONDOWN and event.button == 1:
            if self.username_rect.collidepoint(event.pos): #function that verify if he click on the rectangle
                self.active_field = "username"
            elif self.password_rect.collidepoint(event.pos):
                self.active_field = "password"
            elif self.button_rect.collidepoint(event.pos):
                if self.username.strip() and self.password:
                    return self.username.strip(), self.password
                self.set_status("Saisis un pseudo et un mot de passe.", is_error=True)

        elif event.type == pygame.KEYDOWN:
            if event.key == pygame.K_TAB:
                if self.active_field == "username":
                    self.active_field = "password"
                else:
                    self.active_field = "username"
                return None

            elif event.key in (pygame.K_RETURN, pygame.K_KP_ENTER):
                if self.username.strip() and self.password:
                    return self.username.strip(), self.password
                self.set_status("Saisis un pseudo et un mot de passe.", is_error=True)

            elif event.key == pygame.K_BACKSPACE:
                self.clear_status()
                if self.active_field == "username":
                    self.username = self.username[:-1]
                else:
                    self.password = self.password[:-1]

        elif event.type == pygame.TEXTINPUT:
            self.clear_status()
            if self.active_field == "username" and len(self.username) < 20:
                self.username += event.text
            elif self.active_field == "password" and len(self.password) < 32:
                self.password += event.text

        return None

    def update(self, dt):
        self.cursor_timer += dt
        if self.cursor_timer >= 0.5:
            self.cursor_timer = 0.0
            self.show_cursor = not self.show_cursor

    def draw(self, screen, font=None):
        w, h = screen.get_size()
        neon_purple = (190, 70, 255)

        # background image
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

        # form responsive
        field_w = min(360, int(w * 0.45))
        field_h = max(40, int(h * 0.07))
        center_x = w // 2
        top_y = int(h * 0.32)

        self.username_rect = pygame.Rect(0, 0, field_w, field_h)
        self.username_rect.center = (center_x, top_y)

        self.password_rect = pygame.Rect(0, 0, field_w, field_h)
        self.password_rect.center = (center_x, top_y + field_h + 45)

        self.button_rect = pygame.Rect(0, 0, field_w, field_h + 6)
        self.button_rect.center = (center_x, top_y + (field_h + 45) * 2)

        # title and label
        title_surf = self.title_font.render("SpaceShipBattle", True, neon_purple)
        title_rect = title_surf.get_rect(center=(center_x, int(h * 0.16)))
        screen.blit(title_surf, title_rect)

        user_label = self.ui_font.render("Pseudo", True, neon_purple)
        pass_label = self.ui_font.render("Mot de passe", True, neon_purple)
        screen.blit(user_label, (self.username_rect.x, self.username_rect.y - 28))
        screen.blit(pass_label, (self.password_rect.x, self.password_rect.y - 28))

        # username and mdp
        # border if selected
        user_border = neon_purple if self.active_field == "username" else (80, 95, 120)
        pass_border = neon_purple if self.active_field == "password" else (80, 95, 120)

        pygame.draw.rect(screen, (30, 38, 56), self.username_rect, border_radius=10)
        pygame.draw.rect(screen, user_border, self.username_rect, width=2, border_radius=10)

        pygame.draw.rect(screen, (30, 38, 56), self.password_rect, border_radius=10)
        pygame.draw.rect(screen, pass_border, self.password_rect, width=2, border_radius=10)

        # cursor when tipping
        cursor = "|" if self.show_cursor else ""
        user_display = self.username + (cursor if self.active_field == "username" else "")

        # hiden password
        masked_password = "*" * len(self.password)
        pass_display = masked_password + (cursor if self.active_field == "password" else "")

        input_font = self.ui_font if self.ui_font is not None else font
        user_surf = input_font.render(user_display, True, (255, 255, 255))
        pass_surf = input_font.render(pass_display, True, (255, 255, 255))

        user_text_rect = user_surf.get_rect(midleft=(self.username_rect.x + 12, self.username_rect.centery))
        pass_text_rect = pass_surf.get_rect(midleft=(self.password_rect.x + 12, self.password_rect.centery))
        screen.blit(user_surf, user_text_rect)
        screen.blit(pass_surf, pass_text_rect)

        # submit button
        can_submit = bool(self.username.strip() and self.password)
        btn_fill = neon_purple if can_submit else (48, 36, 70)
        btn_text_color = (16, 14, 26) if can_submit else (180, 170, 200)

        pygame.draw.rect(screen, btn_fill, self.button_rect, border_radius=8)
        pygame.draw.rect(screen, neon_purple, self.button_rect, width=2, border_radius=8)

        btn_surf = self.ui_font.render("Se connecter", True, btn_text_color)
        btn_rect = btn_surf.get_rect(center=self.button_rect.center)
        screen.blit(btn_surf, btn_rect)

        # message d'erreur / etat sous le bouton
        if self.status_message:
            msg_color = (255, 85, 105) if self.status_is_error else (90, 235, 150)
            msg_font = self.ui_font if self.ui_font is not None else font
            msg_surf = msg_font.render(self.status_message, True, msg_color)
            msg_rect = msg_surf.get_rect(center=(center_x, self.button_rect.bottom + 28))
            screen.blit(msg_surf, msg_rect)