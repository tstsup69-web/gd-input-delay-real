#include <Geode/Geode.hpp>
#include <Geode/loader/GameEvent.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/ui/GeodeUI.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

using namespace geode::prelude;

namespace {

constexpr int64_t kMinFrames = 0;
constexpr int64_t kMaxFrames = 30;
constexpr float kBaseSpeedUnitsPerSec = 346.2f; // 1x speed (m_playerSpeed ~= 0.9) -> ~311.58 units/sec
constexpr float kPhysicsFps = 240.0f;

struct AssistConfig {
    bool enabled = true;
    int64_t forgivenessFrames = 4;
    bool smartBuffer = true;
    bool coyoteGrace = true;
    bool grazeForgiveness = true;
};

AssistConfig g_config;

struct PlayerAssistState {
    // Early-click / early-release buffer
    bool hasBufferedJump = false;
    bool releasedEarly = false;
    bool needsAutoRelease = false;
    int bufferedButton = 1;
    uint64_t bufferExpiresAtHalfTick = 0;

    // Coyote-time tracking (late clicks right after leaving a ledge)
    bool wasOnGround = false;
    bool jumpedSinceGround = false;
    uint64_t lastGroundedHalfTick = 0;
};

void refreshConfigFromSettings() {
    auto* mod = Mod::get();
    g_config.enabled = mod->getSettingValue<bool>("enabled");
    g_config.forgivenessFrames = std::clamp<int64_t>(
        mod->getSettingValue<int64_t>("forgiveness-frames"),
        kMinFrames,
        kMaxFrames
    );
    g_config.smartBuffer = mod->getSettingValue<bool>("smart-buffer");
    g_config.coyoteGrace = mod->getSettingValue<bool>("coyote-grace");
    g_config.grazeForgiveness = mod->getSettingValue<bool>("graze-forgiveness");
}

void adjustFramesBy(int64_t delta) {
    auto* mod = Mod::get();
    const int64_t current = mod->getSettingValue<int64_t>("forgiveness-frames");
    const int64_t next = std::clamp<int64_t>(current + delta, kMinFrames, kMaxFrames);
    if (next != current) {
        mod->setSettingValue<int64_t>("forgiveness-frames", next);
    }
}

bool isTouchingAnyOrb(PlayerObject* player) {
    return player && player->m_touchingRings && player->m_touchingRings->count() > 0;
}

bool isGroundBasedMode(PlayerObject* player) {
    if (!player) return false;
    // Cube, Robot, Ball, and Spider rely on ground/orb contact for jumps/flips.
    // Ship, UFO (Bird), Wave (Dart), and Swing accept mid-air inputs directly.
    return !player->m_isShip && !player->m_isBird && !player->m_isDart && !player->m_isSwing;
}

CCRect shrinkRect(CCRect const& r, float scale) {
    const float newW = r.size.width * scale;
    const float newH = r.size.height * scale;
    return CCRect(
        r.origin.x + (r.size.width - newW) * 0.5f,
        r.origin.y + (r.size.height - newH) * 0.5f,
        newW,
        newH
    );
}

} // namespace

class $modify(TimingAssistBaseLayer, GJBaseGameLayer) {
    struct Fields {
        uint64_t m_halfTicks = 0;
        PlayerAssistState m_p1;
        PlayerAssistState m_p2;
        bool m_internalInput = false;
    };

    PlayerAssistState& stateFor(bool isPlayer1) {
        return isPlayer1 ? m_fields->m_p1 : m_fields->m_p2;
    }

    PlayerObject* playerFor(bool isPlayer1) {
        return isPlayer1 ? m_player1 : m_player2;
    }

    void resetAssistState() {
        auto* f = m_fields.self();
        f->m_halfTicks = 0;
        f->m_p1 = PlayerAssistState{};
        f->m_p2 = PlayerAssistState{};
        f->m_internalInput = false;
    }

    void handleButton(bool down, int button, bool isPlayer1) {
        auto* f = m_fields.self();

        if (f->m_internalInput || !g_config.enabled || g_config.forgivenessFrames <= 0) {
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
            return;
        }

        if (!typeinfo_cast<PlayLayer*>(this)) {
            GJBaseGameLayer::handleButton(down, button, isPlayer1);
            return;
        }

        PlayerObject* player = this->playerFor(isPlayer1);
        auto& st = this->stateFor(isPlayer1);

        // Only apply smart buffering & coyote grace to primary jump button (button == 1)
        if (button == 1 && player && !player->m_isDead) {
            const uint64_t windowHalfTicks = static_cast<uint64_t>(g_config.forgivenessFrames) * 2ULL;

            if (down) {
                const bool onGround = player->m_isOnGround;
                const bool touchingOrb = isTouchingAnyOrb(player);

                // 1) Coyote Time: clicked slightly late after walking off a ledge without jumping
                if (g_config.coyoteGrace && isGroundBasedMode(player) && !onGround && !touchingOrb && !st.jumpedSinceGround) {
                    if (f->m_halfTicks <= st.lastGroundedHalfTick + windowHalfTicks) {
                        player->m_isOnGround = true;
                        st.jumpedSinceGround = true;
                        GJBaseGameLayer::handleButton(true, button, isPlayer1);
                        return;
                    }
                }

                // 2) Smart Early-Click Buffer: clicked before touching ground or orb
                if (g_config.smartBuffer && isGroundBasedMode(player) && !onGround && !touchingOrb) {
                    st.hasBufferedJump = true;
                    st.releasedEarly = false;
                    st.bufferedButton = button;
                    st.bufferExpiresAtHalfTick = f->m_halfTicks + windowHalfTicks;
                } else {
                    // On-time click: clear any stale buffer and mark jumped
                    st.hasBufferedJump = false;
                    st.releasedEarly = false;
                    st.jumpedSinceGround = true;
                }
            } else {
                // Player let go early while a buffered jump is waiting: keep the buffered jump alive!
                if (st.hasBufferedJump && f->m_halfTicks <= st.bufferExpiresAtHalfTick) {
                    st.releasedEarly = true;
                }
            }
        }

        // Always forward the real input immediately (ZERO artificial delay!)
        GJBaseGameLayer::handleButton(down, button, isPlayer1);
    }

    void updatePlayerAssist(bool isPlayer1) {
        auto* f = m_fields.self();
        PlayerObject* player = this->playerFor(isPlayer1);
        if (!player || player->m_isDead) return;

        auto& st = this->stateFor(isPlayer1);

        // Track ground contact for coyote grace
        if (player->m_isOnGround) {
            st.lastGroundedHalfTick = f->m_halfTicks;
            if (!st.wasOnGround) {
                st.jumpedSinceGround = false;
            }
        }
        st.wasOnGround = player->m_isOnGround;

        // Release synthetic tap on the next physics step if player had already let go early
        if (st.needsAutoRelease) {
            st.needsAutoRelease = false;
            f->m_internalInput = true;
            GJBaseGameLayer::handleButton(false, st.bufferedButton, isPlayer1);
            f->m_internalInput = false;
        }

        // Fire buffered early click on the exact 240 FPS frame the player lands or touches an orb
        if (st.hasBufferedJump) {
            if (f->m_halfTicks > st.bufferExpiresAtHalfTick) {
                st.hasBufferedJump = false;
                st.releasedEarly = false;
            } else if (player->m_isOnGround || isTouchingAnyOrb(player)) {
                const bool shouldAutoRelease = st.releasedEarly;
                const int btn = st.bufferedButton;
                st.hasBufferedJump = false;
                st.releasedEarly = false;
                st.jumpedSinceGround = true;

                f->m_internalInput = true;
                GJBaseGameLayer::handleButton(true, btn, isPlayer1);
                f->m_internalInput = false;

                if (shouldAutoRelease) {
                    st.needsAutoRelease = true;
                }
            }
        }
    }

    void processCommands(float dt, bool isHalfTick, bool isLastTick) {
        auto* f = m_fields.self();

        if (dt > 0.f) {
            f->m_halfTicks += isHalfTick ? 1ULL : 2ULL;
        }

        if (g_config.enabled && g_config.forgivenessFrames > 0 && typeinfo_cast<PlayLayer*>(this)) {
            this->updatePlayerAssist(true);
            if (m_player2) {
                this->updatePlayerAssist(false);
            }
        }

        GJBaseGameLayer::processCommands(dt, isHalfTick, isLastTick);
    }

    void resetLevelVariables() {
        this->resetAssistState();
        GJBaseGameLayer::resetLevelVariables();
    }
};

class $modify(TimingAssistPlayLayer, PlayLayer) {
    void destroyPlayer(PlayerObject* player, GameObject* object) {
        // Always allow null or GD's internal anticheat spike check to pass untouched.
        if (!g_config.enabled || !g_config.grazeForgiveness || g_config.forgivenessFrames <= 0 ||
            !player || !object || object == m_anticheatSpike) {
            PlayLayer::destroyPlayer(player, object);
            return;
        }

        // Convert the user's N-frame 240 FPS window into game units at the player's current speed.
        const float speed = std::max(0.5f, player->m_playerSpeed);
        const float unitsPer240Frame = (kBaseSpeedUnitsPerSec * speed) / kPhysicsFps;
        const float maxForgiveOverlap = static_cast<float>(g_config.forgivenessFrames) * unitsPer240Frame;

        // Compare approximate inner hitboxes to measure how deep the collision graze is.
        const CCRect pRect = shrinkRect(player->boundingBox(), 0.72f);
        const CCRect oRect = shrinkRect(object->boundingBox(), 0.55f);

        const float overlapX = std::min(pRect.getMaxX(), oRect.getMaxX()) - std::max(pRect.getMinX(), oRect.getMinX());
        const float overlapY = std::min(pRect.getMaxY(), oRect.getMaxY()) - std::max(pRect.getMinY(), oRect.getMinY());

        if (overlapX <= 0.f || overlapY <= 0.f) {
            // Bare edge graze outside inner hitboxes -> forgive!
            return;
        }

        const float minOverlap = std::min(overlapX, overlapY);
        if (minOverlap <= maxForgiveOverlap) {
            // Collision is within the N-frame 240 FPS timing forgiveness margin -> forgive!
            return;
        }

        PlayLayer::destroyPlayer(player, object);
    }

    void resetLevel() {
        if (auto* base = static_cast<TimingAssistBaseLayer*>(static_cast<GJBaseGameLayer*>(this))) {
            base->resetAssistState();
        }
        PlayLayer::resetLevel();
    }
};

$on_mod(Loaded) {
    refreshConfigFromSettings();

    listenForSettingChanges<bool>("enabled", [](bool value) {
        g_config.enabled = value;
    });

    listenForSettingChanges<int64_t>("forgiveness-frames", [](int64_t value) {
        g_config.forgivenessFrames = std::clamp<int64_t>(value, kMinFrames, kMaxFrames);
    });

    listenForSettingChanges<bool>("smart-buffer", [](bool value) {
        g_config.smartBuffer = value;
    });

    listenForSettingChanges<bool>("coyote-grace", [](bool value) {
        g_config.coyoteGrace = value;
    });

    listenForSettingChanges<bool>("graze-forgiveness", [](bool value) {
        g_config.grazeForgiveness = value;
    });
}

$on_game(Loaded) {
    listenForKeybindSettingPresses("keybind-open-menu", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) {
            geode::openSettingsPopup(Mod::get());
        }
    });

    listenForKeybindSettingPresses("keybind-toggle", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) {
            auto* mod = Mod::get();
            mod->setSettingValue<bool>("enabled", !mod->getSettingValue<bool>("enabled"));
        }
    });

    listenForKeybindSettingPresses("keybind-increase", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) {
            adjustFramesBy(1);
        }
    });

    listenForKeybindSettingPresses("keybind-decrease", [](Keybind const&, bool down, bool repeat, double) {
        if (down && !repeat) {
            adjustFramesBy(-1);
        }
    });
}
