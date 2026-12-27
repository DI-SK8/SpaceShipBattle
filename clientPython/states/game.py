import math
import random
import time
import pygame

from network.game_protocol import (
    MSG_PLAYER_DIED,
    MSG_SNAPSHOT,
    pack_input_state,
    unpack_game_frame,
)

WORLD_WIDTH = 1600.0
WORLD_HEIGHT = 1000.0
DRIFT_LINE_MIN_SPEED = 25.0
AIM_DEAD_ZONE = 12.0
POS_SMOOTH_RATE = 16.0
ANGLE_SMOOTH_RATE = 14.0
WRAP_SNAP_DIST = 320.0
SHIP_SPRITE_SCALE = 0.8
PLAYFIELD_MARGIN_PX = 38
TORPEDO_NEON_PURPLE = (195, 70, 255)
MAX_SEND_BUF_BYTES = 4096


def _wrap_angle_diff(target: float, current: float) -> float:
    return (target - current + math.pi) % (2.0 * math.pi) - math.pi


class GameScreen:

    def __init__(self, title_font, ui_font, screen_size=(1100, 700), asteroide_image=None, ship_frames=None):
        self.title_font = title_font
        self.ui_font = ui_font
        self.asteroid_image = asteroide_image
        self.ship_frames = ship_frames or {}

        self._last_size = screen_size
        self.stars = []
        self.asteroids = []

        self._init_starfield(screen_size)
        self._init_asteroids(screen_size, count=3)

        self.user_id = None
        self.player_names = {}
        self.recv_buf = bytearray()
        self.send_buf = bytearray()
        self.seq = 0
        self.last_input_send = 0.0
        self.input_interval = 1.0 / 60.0
        self.connection_closed = False

        self.tick = 0
        self.delta_tick = 0
        self.fps = 0.0
        self.ships = []
        self.torpedoes = []
        self._interp_ships = {}
        self._match_base_stats = None
        self._last_match_stats = (0, 0)

        self._ship_rot_cache = {}
        self._ship_rot_cache_max = 512
        self._last_aim = (1.0, 0.0)

        self.status_message = ""
        self.dead_banner_until = 0.0
        self.last_death_info = None
        self.last_death_match_stats = None
        self.leave_requested = False

        self.world_surf = pygame.Surface((int(WORLD_WIDTH), int(WORLD_HEIGHT)), pygame.SRCALPHA)
        self._scaled_world_surf = None
        self._scaled_world_size = (0, 0)

    def set_player_names(self, names: dict):
        self.player_names = {
            int(k): v.strip()
            for k, v in (names or {}).items()
            if isinstance(v, str) and v.strip()
        }

    def reset_match(self, user_id):
        self.user_id = user_id
        self.recv_buf.clear()
        self.send_buf.clear()
        self.seq = 0
        self.last_input_send = 0.0
        self.connection_closed = False
        self.tick = 0
        self.delta_tick = 0
        self.ships = []
        self.torpedoes = []
        self._interp_ships.clear()
        self._ship_rot_cache.clear()
        self._match_base_stats = None
        self._last_match_stats = (0, 0)
        self._last_aim = (1.0, 0.0)
        self.status_message = ""
        self.dead_banner_until = 0.0
        self.last_death_info = None
        self.last_death_match_stats = None
        self.leave_requested = False

    def handle_event(self, event):
        if event.type == pygame.KEYDOWN and event.key == pygame.K_ESCAPE:
            self.leave_requested = True
            self.send_buf.clear()
            return "LEAVE_GAME"
        return None

    # background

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
            "_cached_angle_q": None,
            "_cached_surf": None,
        }

    def _init_starfield(self, size):
        w, h = size
        self.stars = []
        for _ in range(80):
            layer = random.choice([1, 2, 3])
            self.stars.append({
                "x": random.uniform(0, w),
                "y": random.uniform(0, h),
                "speed": layer * random.uniform(6, 10),
                "radius": 1 if layer == 1 else 2,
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

    #  network and gameplay

    def _flush_send_buf(self, sock):
        if sock is None or self.connection_closed or not self.send_buf:
            return
        while self.send_buf:
            try:
                sent = sock.send(self.send_buf)
            except (BlockingIOError, TimeoutError):
                break
            except (BrokenPipeError, ConnectionResetError, OSError) as exc:
                self.status_message = f"Envoi input impossible : {exc}"
                self.send_buf.clear()
                self.connection_closed = True
                break
            if sent <= 0:
                break
            del self.send_buf[:sent]

    def _ship_name(self, ship):
        username = ship.get("username")
        if isinstance(username, str) and username.strip():
            return username.strip()
        uid = ship.get("user_id")
        if uid is not None:
            return self.player_names.get(int(uid), "")
        return ""

    def _current_match_stats(self, ship=None):
        if ship is None:
            ship = self._get_my_ship()
        if ship is None:
            return self._last_match_stats

        kills = ship["kills"]
        deaths = ship["deaths"]

        if self._match_base_stats is None:
            self._match_base_stats = (kills, deaths)
        else:
            base_k, base_d = self._match_base_stats
            if kills < base_k or deaths < base_d:
                self._match_base_stats = (kills, deaths)

        base_k, base_d = self._match_base_stats
        match_kills = max(0, kills - base_k)
        match_deaths = max(0, deaths - base_d)
        self._last_match_stats = (match_kills, match_deaths)
        return match_kills, match_deaths

    def poll_network(self, sock):
        """Reads the available bytes without blocking and processes SSB1 frames.
        Returns 'PLAYER_DIED', 'DISCONNECTED', or None.
        """
        if sock is None:
            return None

        died_for_me = False
        latest_snapshot = None

        while True:
            try:
                chunk = sock.recv(16384)
            except (BlockingIOError, TimeoutError):
                break
            except (ConnectionResetError, OSError) as exc:
                self.status_message = f"Erreur reseau : {exc}"
                self.connection_closed = True
                return "DISCONNECTED"

            if not chunk:
                self.status_message = "Connexion fermée par le serveur."
                self.connection_closed = True
                return "DISCONNECTED"
            self.recv_buf.extend(chunk)

        while True:
            try:
                frame = unpack_game_frame(self.recv_buf)
            except ValueError as exc:
                self.status_message = f"Trame invalide : {exc}"
                self.recv_buf.clear()
                break

            if frame is None:
                break

            msg_type, data = frame
            if msg_type == MSG_SNAPSHOT:
                latest_snapshot = data
            elif msg_type == MSG_PLAYER_DIED:
                self.last_death_info = data
                if data.get("victim_id") == self.user_id:
                    mk, md = self._current_match_stats()
                    self.last_death_match_stats = (mk, max(1, md))
                    self.dead_banner_until = time.monotonic() + 1.2
                    died_for_me = True

        if latest_snapshot is not None:
            new_tick = latest_snapshot["tick"]
            if self.tick > 0 and new_tick >= self.tick:
                self.delta_tick = new_tick - self.tick
            self.tick = new_tick
            self.ships = latest_snapshot["ships"]
            self.torpedoes = latest_snapshot["torpedoes"]
            self._current_match_stats()
            self._sync_interp_targets()

        return "PLAYER_DIED" if died_for_me else None

    def _sync_interp_targets(self):
        alive_ids = set()
        for s in self.ships:
            if not s["alive"]:
                continue
            uid = s["user_id"]
            alive_ids.add(uid)
            entry = self._interp_ships.get(uid)
            if entry is None:
                self._interp_ships[uid] = {
                    "x": s["x"],
                    "y": s["y"],
                    "angle": s["angle"],
                    "tx": s["x"],
                    "ty": s["y"],
                    "tangle": s["angle"],
                }
            else:
                if abs(s["x"] - entry["x"]) > WRAP_SNAP_DIST or abs(s["y"] - entry["y"]) > WRAP_SNAP_DIST:
                    entry["x"] = s["x"]
                    entry["y"] = s["y"]
                entry["tx"] = s["x"]
                entry["ty"] = s["y"]
                entry["tangle"] = s["angle"]

        for uid in list(self._interp_ships.keys()):
            if uid not in alive_ids:
                del self._interp_ships[uid]

    def _update_interpolation(self, dt):
        pos_alpha = 1.0 - math.exp(-POS_SMOOTH_RATE * dt)
        ang_alpha = 1.0 - math.exp(-ANGLE_SMOOTH_RATE * dt)

        for entry in self._interp_ships.values():
            dx = entry["tx"] - entry["x"]
            dy = entry["ty"] - entry["y"]
            if abs(dx) > WRAP_SNAP_DIST or abs(dy) > WRAP_SNAP_DIST:
                entry["x"] = entry["tx"]
                entry["y"] = entry["ty"]
            else:
                entry["x"] += dx * pos_alpha
                entry["y"] += dy * pos_alpha

            diff = _wrap_angle_diff(entry["tangle"], entry["angle"])
            entry["angle"] += diff * ang_alpha

    def _get_my_ship(self):
        for s in self.ships:
            if s["user_id"] == self.user_id:
                return s
        return None

    def _playfield_rect(self, screen_size):
        w, h = screen_size
        margin_x = min(PLAYFIELD_MARGIN_PX, max(0, (w - 1) // 4))
        margin_y = min(PLAYFIELD_MARGIN_PX, max(0, (h - 1) // 4))
        pw = max(1, w - 2 * margin_x)
        ph = max(1, h - 2 * margin_y)
        return margin_x, margin_y, pw, ph

    def _compute_aim_vector(self, screen_size):
        mx, my = pygame.mouse.get_pos()
        ox, oy, pw, ph = self._playfield_rect(screen_size)

        me = self._get_my_ship()
        if me is None:
            return self._last_aim
        pos = self._interp_ships.get(self.user_id, me)

        world_mx = ((mx - ox) / pw) * WORLD_WIDTH
        world_my = ((my - oy) / ph) * WORLD_HEIGHT
        dx = world_mx - pos["x"]
        dy = world_my - pos["y"]
        norm = math.hypot(dx, dy)
        if norm >= AIM_DEAD_ZONE:
            self._last_aim = (dx / norm, dy / norm)
        return self._last_aim

    def _get_ship_sprite(self, skin_id):
        if not self.ship_frames:
            return None
        if isinstance(self.ship_frames, dict):
            if skin_id in self.ship_frames:
                return self.ship_frames[skin_id]
            idx0 = max(0, skin_id - 1)
            return self.ship_frames.get(idx0)
        if isinstance(self.ship_frames, (list, tuple)):
            idx0 = skin_id - 1
            if 0 <= idx0 < len(self.ship_frames):
                return self.ship_frames[idx0]
        return None

    def _ship_display_angle(self, ship):
        interp = self._interp_ships.get(ship["user_id"])
        if interp is not None:
            return interp["angle"]
        return ship["angle"]

    def _get_rotated_ship_surface(self, skin_id, sprite, angle_rad):
        deg = -math.degrees(angle_rad) - 90.0
        deg_q = int(round(deg)) % 360
        key = (skin_id, id(sprite), deg_q)
        cached = self._ship_rot_cache.get(key)
        if cached is not None:
            return cached

        rotated = pygame.transform.rotozoom(sprite, deg_q, SHIP_SPRITE_SCALE)
        if len(self._ship_rot_cache) >= self._ship_rot_cache_max:
            self._ship_rot_cache.clear()
        self._ship_rot_cache[key] = rotated
        return rotated

    def _blit_scaled_world(self, screen, pw, ph, ox, oy):
        size = (pw, ph)
        if self._scaled_world_surf is None or self._scaled_world_size != size:
            self._scaled_world_surf = pygame.Surface(size, pygame.SRCALPHA)
            self._scaled_world_size = size
        self._scaled_world_surf.fill((0, 0, 0, 0))
        pygame.transform.smoothscale(self.world_surf, size, self._scaled_world_surf)
        screen.blit(self._scaled_world_surf, (ox, oy))

    # --- UPDATE ---

    def update(self, dt, screen_size=None, sock=None, fps=0.0):
        if fps > 0.0:
            self.fps = fps
        elif dt > 1e-6:
            self.fps = 1.0 / dt

        if screen_size is not None:
            w, h = screen_size
            self._sync_bounds(w, h)
        else:
            w, h = self._last_size

        # background
        margin = 60
        images = self._get_valid_images()

        for star in self.stars:
            star["x"] += star["speed"] * dt
            if star["x"] > w:
                star["x"] = -2
                star["y"] = random.uniform(0, max(1, h))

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

        # network
        if self.leave_requested:
            return "LEAVE_GAME"

        net_event = self.poll_network(sock)
        if net_event in ("PLAYER_DIED", "DISCONNECTED"):
            return net_event

        self._update_interpolation(dt)

        now = time.monotonic()
        if sock is not None and not self.connection_closed and (now - self.last_input_send) >= self.input_interval:
            keys = pygame.key.get_pressed()
            mouse_btns = pygame.mouse.get_pressed(3)

            thrust = bool(keys[pygame.K_z])
            fire = bool(keys[pygame.K_SPACE] or mouse_btns[0])

            aim_dx, aim_dy = self._compute_aim_vector((w, h))

            self.seq += 1
            pkt = pack_input_state(self.seq, thrust, fire, aim_dx, aim_dy)
            if len(self.send_buf) + len(pkt) <= MAX_SEND_BUF_BYTES:
                self.send_buf.extend(pkt)
            else:
                self.send_buf[:] = pkt
            self.last_input_send = now

        self._flush_send_buf(sock)
        return None

    # --- DRAW ---

    def draw(self, screen, font=None):
        w, h = screen.get_size()
        self._sync_bounds(w, h)
        ui_font = self.ui_font or font

        screen.fill((10, 9, 18))

        for star in self.stars:
            b = star["brightness"]
            color = (b, b, min(255, b + 20))
            pygame.draw.circle(screen, color, (int(star["x"]), int(star["y"])), star["radius"])

        for ast in self.asteroids:
            if not ast["active"] or ast["base_surf"] is None:
                continue
            angle_q = int(round(ast["angle"] / 2.0) * 2) % 360
            if ast["_cached_surf"] is None or ast["_cached_angle_q"] != angle_q:
                ast["_cached_surf"] = pygame.transform.rotate(ast["base_surf"], angle_q)
                ast["_cached_angle_q"] = angle_q
            rect = ast["_cached_surf"].get_rect(center=(int(ast["x"]), int(ast["y"])))
            screen.blit(ast["_cached_surf"], rect)

        world = self.world_surf
        world.fill((0, 0, 0, 0))

        for t in self.torpedoes:
            sx = int(t["x"])
            sy = int(t["y"])
            tx = int(sx - math.cos(t["angle"]) * 12)
            ty = int(sy - math.sin(t["angle"]) * 12)
            pygame.draw.line(world, TORPEDO_NEON_PURPLE, (tx, ty), (sx, sy), width=3)
            pygame.draw.circle(world, TORPEDO_NEON_PURPLE, (sx, sy), 3)

        for s in self.ships:
            if not s["alive"]:
                continue
            interp = self._interp_ships.get(s["user_id"])
            rx = interp["x"] if interp else s["x"]
            ry = interp["y"] if interp else s["y"]
            sx = int(rx)
            sy = int(ry)
            is_me = s["user_id"] == self.user_id
            display_angle = self._ship_display_angle(s)

            vx = s.get("vx", 0.0)
            vy = s.get("vy", 0.0)
            speed = math.hypot(vx, vy)
            if is_me and speed >= DRIFT_LINE_MIN_SPEED:
                vel_angle = math.atan2(vy, vx)
                dx_tip = int(sx + math.cos(vel_angle) * 26)
                dy_tip = int(sy + math.sin(vel_angle) * 26)
                pygame.draw.line(world, (70, 140, 180), (sx, sy), (dx_tip, dy_tip), width=1)

            sprite = self._get_ship_sprite(s["skin_id"])
            if sprite is not None:
                rotated = self._get_rotated_ship_surface(s["skin_id"], sprite, display_angle)
                rect = rotated.get_rect(center=(sx, sy))
                world.blit(rotated, rect)
            else:
                p1 = (sx + math.cos(display_angle) * 20, sy + math.sin(display_angle) * 20)
                p2 = (sx + math.cos(display_angle + 2.4) * 15, sy + math.sin(display_angle + 2.4) * 15)
                p3 = (sx + math.cos(display_angle - 2.4) * 15, sy + math.sin(display_angle - 2.4) * 15)
                color = (90, 235, 255) if is_me else (255, 110, 130)
                pygame.draw.polygon(world, color, [p1, p2, p3])

            max_sh = max(1.0, s["max_shield"])
            ratio = max(0.0, min(1.0, s["shield"] / max_sh))
            bar_w = 44
            bar_rect = pygame.Rect(sx - bar_w // 2, sy - 32, bar_w, 5)
            pygame.draw.rect(world, (35, 42, 65), bar_rect)
            pygame.draw.rect(
                world,
                (90, 220, 255) if is_me else (255, 120, 135),
                (bar_rect.x, bar_rect.y, int(bar_w * ratio), bar_rect.height),
            )

            if ui_font is not None:
                ship_label = self._ship_name(s)
                if ship_label:
                    label = ui_font.render(ship_label, True, (225, 232, 250))
                    world.blit(label, label.get_rect(center=(sx, sy - 44)))

        ox, oy, pw, ph = self._playfield_rect((w, h))
        self._blit_scaled_world(screen, pw, ph, ox, oy)

        if ui_font is not None:
            me = self._get_my_ship()
            hud_lines = [
                f"FPS: {self.fps:.0f} | Tick: {self.tick} (dTick: {self.delta_tick}) | ESC: Retour lobby"
            ]
            if me is not None:
                spd = math.hypot(me.get("vx", 0.0), me.get("vy", 0.0))
                match_kills, _ = self._current_match_stats(me)
                hud_lines.append(
                    f"Bouclier: {int(me['shield'])}/{int(me['max_shield'])} | Vitesse: {spd:.0f}"
                )

                kills_surf = ui_font.render(f"Kills: {match_kills}", True, (240, 245, 255))
                screen.blit(kills_surf, kills_surf.get_rect(midleft=(18, h // 2)))

            if self.status_message:
                hud_lines.append(self.status_message)

            for i, txt in enumerate(hud_lines):
                surf = ui_font.render(txt, True, (240, 245, 255))
                screen.blit(surf, (18, 14 + i * 26))

        if self.title_font is not None and time.monotonic() < self.dead_banner_until and self.last_death_info:
            mk, _ = self.last_death_match_stats or self._last_match_stats
            msg = f"Vaisseau detruit ! (Kills: {mk})"
            banner = self.title_font.render(msg, True, (255, 110, 125))
            screen.blit(banner, banner.get_rect(center=(w // 2, h // 2)))