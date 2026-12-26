// 8-ball pool between two PCs. No Windows, no Peggle and no connection in here: messages go in and out as bytes.
//
// Both PCs work out every shot and the rules themselves, from whole numbers. Only the one whose turn it is sends a shot,
// with the table it was played from and the table it leads to. The other one plays the same shot on its own table and
// compares; if they ever differ, the shooter's table counts for both. The whole outcome is known as soon as the shot is
// played, the rolling balls are only for the eyes. So a slow or stopped picture can't change anything.
//
// With the shot clock the PC of the one whose turn it is decides that his time is over, and says so in a message that
// counts as his turn. The other PC shows the same time and waits at 0. If nothing comes any more, the connection is lost.
#pragma once
#include <string>
#include "pool_play.h"
namespace pool {

constexpr size_t kMaxMessage = 400;                     // bytes; no message is longer
using Bytes = std::vector<uint8_t>;

struct Record {                                         // of one shot, as this PC worked it out
    uint32_t game = 0, seed = 0, number = 0;
    int shooter = 0, me = 0;
    bool timeUp = false;                                // no shot: his time was over. The stroke is empty then
    Stroke stroke;
    Position before, after;
    int ticks = 0;
    bool otherBefore = false, otherAfter = false;       // the shooter had another table: it counted
};

enum class Trouble : uint8_t { None, Refused, Stuck };  // Refused: something that the same mod never sends. Stuck: no answer any more

class Session final : public IPlay {
public:
    // me: 0 host, 1 joiner; these are also the players of the game. The host's tuning counts, the joiner's isn't used.
    Session(uint32_t game, uint32_t seed, int me, int whoBreaks, const Tuning& tuning);

    void Receive(const uint8_t* data, size_t size);
    void Update(uint32_t ms);                           // once a frame, also while nothing is drawn
    std::vector<Bytes> TakeOutgoing();
    std::vector<Record> TakeRecords();

    uint32_t Game() const { return m_game; }
    int Me() const { return m_me; }
    bool Mine() const;                                  // may I play now?
    bool Waiting() const;                               // for the other one to have seen my shot too
    uint32_t Quiet() const { return m_quiet; }          // ms since the other one did anything, while it is up to him
    int Winner() const;                                 // -1: open. Known when the last shot is played, not when it has ended
    bool Over() const;                                  // that shot has ended here too
    Trouble Broken() const { return m_trouble; }
    int Differences() const { return m_differences; }   // shots after which the two tables were not the same

    // For the screen. New does nothing: a new game is a new session. Advance does nothing: Update does it.
    void New(uint32_t, int) override {}
    void Advance(double) override {}
    void SetTuning(const Tuning& t) override;           // only the host's
    Tuning GetTuning() const override { return m_table->GetTuning(); }
    void SetClock(double seconds, bool) override;       // only the host's, in whole seconds; the shooter's PC always decides
    bool Clock() const { return m_clock > 0; }
    void TimeUp() override;                             // ends my turn. Nothing if it isn't mine
    void MouseMove(double x, double y) override { m_table->MouseMove(x, y); }
    void MouseDown(double x, double y) override { m_table->MouseDown(x, y); }
    void MouseUp(double x, double y) override;
    void CancelPull() override { m_table->CancelPull(); }
    void FineAim(int steps) override { if (Mine()) m_table->FineAim(steps); }
    const View& Now() const override { return m_table->Now(); }
    std::vector<Happened> TakeHappened() override { return m_table->TakeHappened(); }

private:
    struct Shot { bool here = false, timeUp = false; uint32_t number = 0, tuning = 0; Stroke stroke; Position before, after; u64 hash = 0; };
    std::unique_ptr<ITable> m_table;
    uint32_t m_game, m_seed; int m_me;
    uint32_t m_shots = 0;                               // played so far
    int m_shooter = -1;                                 // of the last one
    bool m_seen = true, m_told = true;                  // the other one has seen my shot; I have told that I saw his
    u64 m_hash = 0;                                     // of the table after his last shot, as I worked it out
    Shot m_next;                                        // his next shot, while his last one still rolls here
    Pose m_pose, m_shown; bool m_posed = false;         // his latest; the last one I sent
    bool m_sentPose = false;
    std::vector<Tuning> m_tunings;                      // host: all that were sent, by number
    uint32_t m_tuning = 0, m_leastTuning = 0;           // joiner: number of the one I play with. Host: of the joiner's last shot
    Tuning m_newTuning; uint32_t m_newNumber = 0;       // joiner: the latest that came
    int m_clock = 0, m_sentClock = 0;                   // seconds for a shot, 0: any
    uint32_t m_quiet = 0, m_sincePose = 0, m_sinceTuning = 0;
    int m_differences = 0;
    Trouble m_trouble = Trouble::None;
    std::vector<Bytes> m_out; std::vector<Record> m_records;

    bool Rolling() const { return m_table->Now().phase == Phase::Rolling; }
    void Refuse() { m_trouble = Trouble::Refused; m_table->Watch(true); }
    void Follow();
    void SendTuning();
    void SendPose();
    void SendShot(const Stroke& s);
    void RunClock(uint32_t ms);
    void PlayNext();
    void UseNewTuning();
    void Note(const Stroke* s, const Position& before, bool otherBefore, bool otherAfter);
};

} // namespace pool
