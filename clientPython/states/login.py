import math
import pygame
import pygame_gui

from utils.ui import make_manager


class LoginScreen:

    def __init__(self, title_font, ui_font, bg_image=None):
        self.title_font = title_font
        self.ui_font = ui_font

        self.bg_image = bg_image
        self._scaled_bg = None
        self._bg_size = None
        self._bg_overlay = None

        self.status_message = ""
        self.status_is_error = True

        self._size = None
        self.manager = make_manager((1100, 700))
        rect = pygame.Rect(0, 0, 300, 45)
        self.username_entry = pygame_gui.elements.UITextEntryLine(rect, manager=self.manager)
        self.username_entry.set_text_length_limit(32)
        self.password_entry = pygame_gui.elements.UITextEntryLine(rect, manager=self.manager)
        self.password_entry.set_text_length_limit(64)
        self.password_entry.set_text_hidden(True)
        self.login_button = pygame_gui.elements.UIButton(rect, "Se connecter", manager=self.manager)
        self._focus(self.username_entry)

    def _focus(self, entry):
        self.manager.set_focus_set(entry)

    def reset(self, clear_username=False):
        if clear_username:
            self.username_entry.set_text("")
        self.password_entry.set_text("")
        self._focus(self.username_entry)
        self.clear_status()

    def set_status(self, message, is_error=True):
        self.status_message = message
        self.status_is_error = is_error

    def clear_status(self):
        self.status_message = ""

    def _try_submit(self):
        username = self.username_entry.get_text().strip()
        password = self.password_entry.get_text()
        if len(username) < 3 or not password:
            self.set_status("Saisis un pseudo (3 car. min.) et un mot de passe.", is_error=True)
            return None
        return username, password

    def handle_event(self, event):
        if event.type == pygame.KEYDOWN and event.key == pygame.K_TAB:
            to_password = self.username_entry.is_focused
            self._focus(self.password_entry if to_password else self.username_entry)
            return None

        if event.type == pygame.KEYDOWN and event.key in (pygame.K_RETURN, pygame.K_KP_ENTER):
            return self._try_submit()

        self.manager.process_events(event)

        if event.type == pygame_gui.UI_BUTTON_PRESSED and event.ui_element == self.login_button:
            return self._try_submit()
        if event.type == pygame_gui.UI_TEXT_ENTRY_CHANGED:
            self.clear_status()
        return None

    def update(self, dt):
        self.manager.update(dt)

    def _layout(self, w, h):
        self._size = (w, h)
        self.manager.set_window_resolution((w, h))

        field_w = min(360, max(220, int(w * 0.45)))
        field_h = max(40, int(h * 0.07))
        x = w // 2 - field_w // 2
        top = int(h * 0.32) - field_h // 2
        step = field_h + 45

        for element, y, height in (
            (self.username_entry, top, field_h),
            (self.password_entry, top + step, field_h),
            (self.login_button, top + 2 * step, field_h + 6),
        ):
            element.set_position((x, y))
            element.set_dimensions((field_w, height))
            element.rebuild()

    def draw(self, screen, font=None):
        w, h = screen.get_size()
        neon_purple = (190, 70, 255)

        title_font = self.title_font or font
        ui_font = self.ui_font or font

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

        if self._size != (w, h):
            self._layout(w, h)
        center_x = w // 2

        if title_font is not None:
            title_surf = title_font.render("SpaceShipBattle", True, neon_purple)
            title_rect = title_surf.get_rect(center=(center_x, int(h * 0.16)))
            screen.blit(title_surf, title_rect)

        if ui_font is not None:
            for text, entry in (("Pseudo", self.username_entry), ("Mot de passe", self.password_entry)):
                label = ui_font.render(text, True, neon_purple)
                screen.blit(label, (entry.rect.x, entry.rect.y - 28))

        self.manager.draw_ui(screen)

        if ui_font is not None and self.status_message:
            msg_color = (255, 85, 105) if self.status_is_error else (90, 235, 150)
            msg_surf = ui_font.render(self.status_message, True, msg_color)
            screen.blit(msg_surf, msg_surf.get_rect(center=(center_x, self.login_button.rect.bottom + 28)))