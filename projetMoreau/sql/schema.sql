PRAGMA foreign_keys = OFF;

-- DROP VIEW IF EXISTS v_hall_of_fame;
-- DROP VIEW IF EXISTS v_player_profile;
--
-- DROP TABLE IF EXISTS match_participants;
-- DROP TABLE IF EXISTS matches;
-- DROP TABLE IF EXISTS player_stats;
-- DROP TABLE IF EXISTS ship_configs;
-- DROP TABLE IF EXISTS users;

PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS users (
                                     id INTEGER PRIMARY KEY AUTOINCREMENT,
                                     username TEXT NOT NULL UNIQUE COLLATE NOCASE,
                                     password_hash TEXT NOT NULL,
                                     created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
                                     last_login_at TEXT,
                                     CHECK (length(trim(username)) BETWEEN 3 AND 32)
);

CREATE TABLE IF NOT EXISTS ship_configs (
                                            user_id INTEGER PRIMARY KEY,
                                            skin_id INTEGER NOT NULL DEFAULT 1,
                                            propulsion INTEGER NOT NULL DEFAULT 3,
                                            inertia_control INTEGER NOT NULL DEFAULT 3,
                                            torpedo_speed INTEGER NOT NULL DEFAULT 3,
                                            torpedo_range INTEGER NOT NULL DEFAULT 3,
                                            fire_rate INTEGER NOT NULL DEFAULT 3,
                                            torpedo_power INTEGER NOT NULL DEFAULT 3,
                                            shield_power INTEGER NOT NULL DEFAULT 3,
                                            shield_recharge INTEGER NOT NULL DEFAULT 3,
                                            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
                                            FOREIGN KEY (user_id) REFERENCES users(id) ON DELETE CASCADE,
                                            CHECK (skin_id BETWEEN 1 AND 16),
                                            CHECK (propulsion BETWEEN 1 AND 5),
                                            CHECK (inertia_control BETWEEN 1 AND 5),
                                            CHECK (torpedo_speed BETWEEN 1 AND 5),
                                            CHECK (torpedo_range BETWEEN 1 AND 5),
                                            CHECK (fire_rate BETWEEN 1 AND 5),
                                            CHECK (torpedo_power BETWEEN 1 AND 5),
                                            CHECK (shield_power BETWEEN 1 AND 5),
                                            CHECK (shield_recharge BETWEEN 1 AND 5),
                                            CHECK (
                                                propulsion + inertia_control + torpedo_speed + torpedo_range +
                                                fire_rate + torpedo_power + shield_power + shield_recharge = 24
                                                )
);

CREATE TABLE IF NOT EXISTS player_stats (
                                            user_id INTEGER PRIMARY KEY,
                                            wins INTEGER NOT NULL DEFAULT 0,
                                            losses INTEGER NOT NULL DEFAULT 0,
                                            kills INTEGER NOT NULL DEFAULT 0,
                                            deaths INTEGER NOT NULL DEFAULT 0,
                                            games_played INTEGER NOT NULL DEFAULT 0,
                                            shots_fired INTEGER NOT NULL DEFAULT 0,
                                            shots_hit INTEGER NOT NULL DEFAULT 0,
                                            updated_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
                                            FOREIGN KEY (user_id) REFERENCES users(id) ON DELETE CASCADE,
                                            CHECK (wins >= 0 AND losses >= 0 AND kills >= 0 AND deaths >= 0 AND games_played >= 0)
);

CREATE TABLE IF NOT EXISTS matches (
                                       id INTEGER PRIMARY KEY AUTOINCREMENT,
                                       started_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
                                       ended_at TEXT,
                                       status TEXT NOT NULL DEFAULT 'active',
                                       CHECK (status IN ('active', 'finished'))
);

CREATE TABLE IF NOT EXISTS match_participants (
                                                  match_id INTEGER NOT NULL,
                                                  user_id INTEGER NOT NULL,
                                                  kills INTEGER NOT NULL DEFAULT 0,
                                                  deaths INTEGER NOT NULL DEFAULT 0,
                                                  won INTEGER NOT NULL DEFAULT 0,
                                                  joined_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
                                                  PRIMARY KEY (match_id, user_id),
                                                  FOREIGN KEY (match_id) REFERENCES matches(id) ON DELETE CASCADE,
                                                  FOREIGN KEY (user_id) REFERENCES users(id) ON DELETE CASCADE,
                                                  CHECK (kills >= 0 AND deaths >= 0 AND won IN (0, 1))
);

CREATE INDEX IF NOT EXISTS idx_player_stats_ranking
    ON player_stats (kills DESC, wins DESC, deaths ASC);

CREATE VIEW IF NOT EXISTS v_player_profile AS
SELECT
    u.id AS user_id,
    u.username,
    u.last_login_at,
    s.wins,
    s.losses,
    s.kills,
    s.deaths,
    s.games_played,
    c.skin_id,
    c.propulsion,
    c.inertia_control,
    c.torpedo_speed,
    c.torpedo_range,
    c.fire_rate,
    c.torpedo_power,
    c.shield_power,
    c.shield_recharge
FROM users u
         LEFT JOIN player_stats s ON s.user_id = u.id
         LEFT JOIN ship_configs c ON c.user_id = u.id;

CREATE VIEW IF NOT EXISTS v_hall_of_fame AS
SELECT
    u.id AS user_id,
    u.username,
    s.kills,
    s.deaths,
    CASE
        WHEN s.deaths = 0 THEN CAST(s.kills AS REAL)
        ELSE ROUND(CAST(s.kills AS REAL) / s.deaths, 2)
        END AS kd_ratio,
    s.wins,
    s.losses,
    s.games_played,
    CASE
        WHEN (s.wins + s.losses) = 0 THEN 0.0
        ELSE ROUND(100.0 * s.wins / (s.wins + s.losses), 1)
        END AS win_rate_pct
FROM users u
         JOIN player_stats s ON s.user_id = u.id
ORDER BY s.kills DESC, s.wins DESC, kd_ratio DESC, u.username ASC;


-- BEGIN TRANSACTION;
--
-- INSERT INTO users (username, password_hash, last_login_at) VALUES
--                                                                ('nova_ace',    '$2b$12$test_hash_nova_ace_0001',    '2026-12-20 18:10:00'),
--                                                                ('void_hunter', '$2b$12$test_hash_void_hunter_002', '2026-12-21 20:05:00'),
--                                                                ('star_drift',  '$2b$12$test_hash_star_drift_003',  '2026-12-22 14:30:00'),
--                                                                ('ion_rookie',  '$2b$12$test_hash_ion_rookie_004',  NULL);
--
-- -- 3+3+3+3+3+3+3+3 = 24
-- -- 4+4+4+4+3+3+1+1 = 24
-- -- 2+2+5+4+4+4+2+1 = 24
-- -- 3+4+2+3+3+3+4+2 = 24
-- INSERT INTO ship_configs (
--     user_id, skin_id, propulsion, inertia_control, torpedo_speed,
--     torpedo_range, fire_rate, torpedo_power, shield_power, shield_recharge
-- )
-- SELECT id, 1, 3, 3, 3, 3, 3, 3, 3, 3 FROM users WHERE username = 'nova_ace'
-- UNION ALL
-- SELECT id, 4, 4, 4, 4, 4, 3, 3, 1, 1 FROM users WHERE username = 'void_hunter'
-- UNION ALL
-- SELECT id, 7, 2, 2, 5, 4, 4, 4, 2, 1 FROM users WHERE username = 'star_drift'
-- UNION ALL
-- SELECT id, 2, 3, 4, 2, 3, 3, 3, 4, 2 FROM users WHERE username = 'ion_rookie';
--
-- INSERT INTO player_stats (
--     user_id, wins, losses, kills, deaths, games_played, shots_fired, shots_hit
-- )
-- SELECT id, 6, 2, 19, 5, 8, 420, 134 FROM users WHERE username = 'nova_ace'
-- UNION ALL
-- SELECT id, 4, 4, 14, 9, 8, 365, 98  FROM users WHERE username = 'void_hunter'
-- UNION ALL
-- SELECT id, 3, 3, 11, 7, 6, 290, 74  FROM users WHERE username = 'star_drift'
-- UNION ALL
-- SELECT id, 0, 2, 1,  6, 2, 75,  12  FROM users WHERE username = 'ion_rookie';
--
-- INSERT INTO matches (started_at, ended_at, status) VALUES
--                                                        ('2026-12-21 20:00:00', '2026-12-21 20:15:00', 'finished'),
--                                                        ('2026-12-22 14:25:00', NULL,                  'active');
--
-- INSERT INTO match_participants (match_id, user_id, kills, deaths, won)
-- SELECT 1, id, 7, 1, 1 FROM users WHERE username = 'nova_ace'
-- UNION ALL
-- SELECT 1, id, 4, 3, 0 FROM users WHERE username = 'void_hunter'
-- UNION ALL
-- SELECT 1, id, 2, 4, 0 FROM users WHERE username = 'star_drift'
-- UNION ALL
-- SELECT 2, id, 3, 1, 0 FROM users WHERE username = 'star_drift'
-- UNION ALL
-- SELECT 2, id, 1, 2, 0 FROM users WHERE username = 'ion_rookie';
--
-- COMMIT;