// Online pool in the Duel mod: stands between the match (who plays, wins, leaving), the session with the balls and
// the turns (pool/pool_online.h), and the screen. Part of duel_main.cpp, which includes it once.
#pragma once
#include <functional>
#include <memory>
#include <string>
#include "duel.h"
#include "pool/pool_online.h"
#include "pool/pool_screen.h"
#include "pool/pool_trace.h"

namespace pvp {
namespace duel {
namespace poolgame {

constexpr uint32_t kSlowAim = 60000, kSlowAnswer = 5000;    // ms until the screen says that we are still waiting

struct Hooks {
    std::function<void(const Message&)> send;
    std::function<void(const std::string& file, const std::string& text)> record;
    std::function<void(const std::string&)> log;            // numbers only, never a name
    std::function<void()> opening;                          // right before the table is shown
};

class Host {
public:
    Host(IMatch& match, Hooks hooks) : m_match(match), m_hooks(std::move(hooks)) {}

    bool On() const { return m_session != nullptr; }        // our game is on the screen, or its result
    bool MyTurn() const { return m_session && m_session->Mine(); }

    // After everything that can change the match: opens the table for a new game, and closes it when it is over with.
    void Follow(uint32_t now) {
        const View& v = m_match.Get();
        if (v.phase == Phase::Pool) {
            if (m_session && m_session->Game() == v.setup.id) return;
            m_session = std::make_shared<::pool::Session>(v.setup.id, v.setup.level.seed, v.me, v.shooter, ::pool::screen::LastTuning());
            m_session->SetClock(m_clock ? ::pool::kShotSeconds : 0, true);     // the host's counts
            m_last = now; m_differences = 0; m_won = false;
            ui::Open(false);
            m_hooks.opening();
            ::pool::screen::OpenOnline(m_session, v.setup.level.seed, Seen());
            m_hooks.log("pool: online game " + std::to_string(v.setup.id) + ", player " + std::to_string(v.shooter + 1) + " breaks");
        } else if (m_session && (v.phase != Phase::Over || !v.setup.pool)) {
            Close();                                        // stopped, or the host wants to play Duel next
        }
    }
    void Close() {
        if (!m_session) return;
        m_session.reset();
        ::pool::screen::Close();
    }

    void Receive(const Message& m) {
        if (!m_session) return;
        m_session->Receive(m.data.data(), m.data.size());
        // At once: the next message of this frame may say that he left, and then the match must know that he had won or lost
        if (m_session->Winner() >= 0 && !m_won) m_match.PoolWon(m_session->Winner(), false);
    }

    // Once a frame, whatever is on the screen: the other player doesn't wait for our picture.
    void Step(uint32_t now) {
        Follow(now);
        if (!m_session) return;
        const auto keep = m_session;                        // a call below may end the game
        keep->Update(now - m_last);
        m_last = now;
        if (keep->Me() == 0) m_clock = keep->Clock();       // for another game too
        Send();
        const std::string them = m_match.Get().names[1 - keep->Me()];
        if (keep->Broken() == ::pool::Trouble::Refused) m_match.PoolBroken(End::Refused, them + "'s game sent something that makes no sense");
        else if (keep->Broken() == ::pool::Trouble::Stuck) m_match.PoolBroken(End::OutOfStep, "Waited too long for " + them + "'s game");
        if (keep->Winner() >= 0 && !m_won) {
            m_won = keep->Over();
            m_match.PoolWon(keep->Winner(), m_won);
        }
        Follow(now);
        if (m_session) ::pool::screen::SetOnline(Seen());
    }

    void Send() {
        if (!m_session) return;
        for (::pool::Bytes& b : m_session->TakeOutgoing()) {
            Message m;
            m.type = MsgType::Pool;
            m.data = std::move(b);
            m_hooks.send(m);
        }
        for (const ::pool::Record& r : m_session->TakeRecords()) m_hooks.record(::pool::trace::FileName(r), ::pool::trace::Text(r));
        if (m_session->Differences() != m_differences) {
            m_differences = m_session->Differences();
            m_hooks.log("pool: the two tables differed " + std::to_string(m_differences) + " times in this game; the shooter's counted");
        }
    }

private:
    IMatch& m_match;
    Hooks m_hooks;
    std::shared_ptr<::pool::Session> m_session;
    uint32_t m_last = 0;
    int m_differences = 0;
    bool m_clock = true;                                    // as the host left it
    bool m_won = false;                                     // the match has the result

    static std::string Printable(const std::string& s) {    // what the game's fonts can show
        std::string out;
        for (unsigned char c : s.substr(0, 24)) out += c < 32 || c > 126 ? '?' : c == '\\' || c == '|' ? '/' : static_cast<char>(c);
        return out;
    }
    ::pool::screen::Online Seen() const {
        const View& v = m_match.Get();
        ::pool::screen::Online o;
        o.me = v.me;
        for (int p = 0; p < kPlayers; ++p) {
            o.names[p] = Printable(v.names[static_cast<size_t>(p)]);
            o.wins[p] = v.wins[static_cast<size_t>(p)];
        }
        o.over = v.phase == Phase::Over;
        o.winner = v.winner;
        o.mine = !o.over && m_session->Mine();
        o.waiting = m_session->Waiting();
        o.slow = !o.over && !o.mine && m_session->Quiet() >= (o.waiting ? kSlowAnswer : kSlowAim);
        o.iAgreed = v.iAgreed;
        o.theyAgreed = v.theyAgreed;
        if (v.end != End::None) o.ended = v.end == End::Dropped ? "The connection was lost" : Printable(v.names[static_cast<size_t>(1 - v.me)]) + " left the game";
        o.differences = m_session->Differences();
        o.clock = m_session->Clock();
        o.time = m_last;
        return o;
    }
};

} // namespace poolgame
} // namespace duel
} // namespace pvp
