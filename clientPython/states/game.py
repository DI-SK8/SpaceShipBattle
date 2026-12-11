import random
import pygame


class GameScreen:

    def __init__(self, title_font, ui_font, screen_size=(1100, 700), asteroide_image=None):
        self.title_font = title_font
        self.ui_font = ui_font
        self.asteroid_image = asteroide_image

        self._last_size = screen_size
        self.stars = []
        self.asteroids = []

        self._init_starfield(screen_size)
        self._init_asteroids(screen_size, count=3) # number of asteroid

    def _get_valid_images(self):

        if not self.asteroid_image:
            return []
        if isinstance(self.asteroid_image, (list, tuple)):
            return [img for img in self.asteroid_image if img is not None]
        return [self.asteroid_image]

    def _make_asteroid(self, w, h, images, spawn_anywhere=True):

        chosen_img = random.choice(images)
        scale = random.uniform(0.35, 0.95)
        new_w = max(16, int(chosen_img.get_width() * scale))
        new_h = max(16, int(chosen_img.get_height() * scale))


        base_surf = pygame.transform.smoothscale(chosen_img, (new_w, new_h))
        radius = max(10.0, new_w * 0.5)

        margin = 60
        if spawn_anywhere:

            x = random.uniform(0, max(1, w))
            y = random.uniform(0, max(1, h))
        else:
            # when come from the border
            side = random.choice(["top", "left", "right"])
            if side == "top":
                x = random.uniform(0, max(1, w))
                y = -margin
            elif side == "left":
                x = -margin
                y = random.uniform(0, max(1, h))
            else:
                x = w + margin
                y = random.uniform(0, max(1, h))

        return {
            "active": True,
            "respawn_timer": 0.0,
            "x": x,
            "y": y,
            "vx": random.uniform(-45, 45) or 25.0,
            "vy": random.uniform(20, 65),
            "scale": scale,
            "radius": radius,
            "angle": random.uniform(0, 360),
            "rot_speed": random.uniform(-65, 65),
            "base_surf": base_surf,
        }

    def _init_starfield(self, size):
        w, h = size
        self.stars = []
        for _ in range(80): # number of star
            layer = random.choice([1, 2, 3])  # 1 = far and slow, 3 = near and fast
            self.stars.append({
                "x": random.uniform(0, w),
                "y": random.uniform(0, h),
                "speed": layer * random.uniform(6, 10),
                "radius": 1 if layer == 1 else (2 if layer == 2 else 2),
                "brightness": 100 + layer * 40,
            })

    def _init_asteroids(self, size, count=3):
        w, h = size
        self.asteroids = []
        images = self._get_valid_images()


        if not images:
            return

        for _ in range(count):
            self.asteroids.append(self._make_asteroid(w, h, images, spawn_anywhere=True))

    def _sync_bounds(self, w, h):
        # for the responsive
        if (w, h) != self._last_size:
            old_w, old_h = self._last_size
            if old_w > 0 and old_h > 0:
                sx = w / old_w
                sy = h / old_h
                for star in self.stars:
                    star["x"] = (star["x"] * sx) % max(1, w)
                    star["y"] = (star["y"] * sy) % max(1, h)
                for ast in self.asteroids:
                    if ast["active"]:
                        ast["x"] = (ast["x"] * sx) % max(1, w)
                        ast["y"] = (ast["y"] * sy) % max(1, h)
            self._last_size = (w, h)

    # UPDATE
    def update(self, dt, screen_size=None):
        if screen_size is not None:
            w, h = screen_size
            self._sync_bounds(w, h)
        else:
            w, h = self._last_size

        margin = 60
        images = self._get_valid_images()

        # for horizontal stars
        for star in self.stars:
            star["x"] += star["speed"] * dt
            if star["x"] > w:
                star["x"] = -2
                star["y"] = random.uniform(0, max(1, h))

        # movement of asterodie
        for i, ast in enumerate(self.asteroids):
            if ast["active"]:
                ast["x"] += ast["vx"] * dt
                ast["y"] += ast["vy"] * dt
                ast["angle"] = (ast["angle"] + ast["rot_speed"] * dt) % 360


                out_of_bounds = (
                    ast["y"] > h + margin
                    or ast["y"] < -margin
                    or ast["x"] > w + margin
                    or ast["x"] < -margin
                )
                if out_of_bounds:
                    ast["active"] = False
                    ast["respawn_timer"] = random.uniform(1.5, 5.0)
            else:

                ast["respawn_timer"] -= dt
                if ast["respawn_timer"] <= 0 and images:
                    self.asteroids[i] = self._make_asteroid(w, h, images, spawn_anywhere=False)

    # DRAW
    def draw(self, screen, font=None):
        w, h = screen.get_size()
        self._sync_bounds(w, h)

        screen.fill((10, 9, 18))

        #Backend stars
        for star in self.stars:
            b = star["brightness"]
            color = (b, b, min(255, b + 20))
            pygame.draw.circle(screen, color, (int(star["x"]), int(star["y"])), star["radius"])

        # display of asteroide
        for ast in self.asteroids:
            if not ast["active"] or ast["base_surf"] is None:
                continue
            cx, cy = ast["x"], ast["y"]
            rotated_surf = pygame.transform.rotate(ast["base_surf"], ast["angle"])
            rect = rotated_surf.get_rect(center=(int(cx), int(cy)))
            screen.blit(rotated_surf, rect)