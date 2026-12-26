// The aiming line of 8-ball pool against two witnesses: plain geometry, and what the shot then really does.
#include "pool_test.h"

struct Meets { int ball = -1; Point at; double spare = 1e9; };      // spare: how clearly it hits or misses, in pixels
static Meets Geometry(const View& v, double angle, const Table& t) {
    const Point c = v.balls[0].at; const double dx = std::cos(angle), dy = std::sin(angle);
    double best = 1e9; Meets m;
    auto circle = [&](double x, double y, double r, int ball) {
        const double fx = x - c.x, fy = y - c.y, along = fx * dx + fy * dy, off = std::fabs(fx * dy - fy * dx);
        if (along <= 0) return;
        if (along - r < best) m.spare = std::fmin(m.spare, std::fabs(off - r));
        if (off >= r) return;
        const double d = along - std::sqrt(r * r - off * off);
        if (d < best) { best = d; m.ball = ball; }
    };
    const double one = 65536, px = kTableX, py = kTableY;
    for (int i = 1; i < kBalls; ++i) if (v.balls[i].in) circle(v.balls[i].at.x, v.balls[i].at.y, 18, i);
    for (const Pt& j : t.jaw) circle(px + j.x / one, py + j.y / one, 14, -1);
    for (const Pocket& k : t.pocket) circle(px + k.x / one, py + k.y / one, k.r / one, -1);
    const double co = t.corner / one, si = t.side / one;
    auto wall = [&](double d, bool lengthwise) {
        if (!(d >= 0) || d >= best) return;
        const double p = lengthwise ? c.x + dx * d - px : c.y + dy * d - py, end = lengthwise ? 560 : 280;
        if (p < co || p > end - co || (lengthwise && std::fabs(p - 280) < si)) return;
        best = d; m.ball = -1;
    };
    if (dy < 0) wall((py + 9 - c.y) / dy, true); else if (dy > 0) wall((py + 271 - c.y) / dy, true);
    if (dx < 0) wall((px + 9 - c.x) / dx, false); else if (dx > 0) wall((px + 551 - c.x) / dx, false);
    m.at = {c.x + dx * best, c.y + dy * best};
    return m;
}

int main() {
    Random r(11); auto p = CreatePlay();
    int tables = 0, lines = 0, shots = 0, reached = 0, other = 0; double worstPlace = 0, worstReal = 0, worstSide = 0, worstChange = 0, worstCue = 0; int cueLines = 0, cueStops = 0;
    for (int game = 0; shots < 4000; ++game) {
        Tuning t; if (game % 3) t = {i32(400 + r.Below(3600)), i32(250 + r.Below(1750)), i32(700 + r.Below(701))};
        p->SetTuning(t); Begin(*p, game, game & 1);
        const Table table(t.rollPerMille, t.powerPerMille, t.pocketPerMille);
        for (int turn = 0; turn < 60 && p->Now().phase != Phase::Over; ++turn) {
            if (p->Now().phase == Phase::Placing) Place(*p, r);
            if (p->Now().phase != Phase::Aiming) { CHECK(!"can aim"); break; }
            ++tables;
            const View start = p->Now(); const Point cue = start.balls[0].at;
            double angle = 0;
            for (int k = 0; k < 25; ++k) {                          // geometry, all around
                angle = r.In(-3.1415926, 3.1415926);
                if (k > 12) { const int b = 1 + int(r.Below(15)); if (start.balls[b].in) angle = std::atan2(start.balls[b].at.y - cue.y, start.balls[b].at.x - cue.x) + r.In(-.1, .1); }
                const double reach = r.In(20, 500); p->MouseMove(cue.x + std::cos(angle) * reach, cue.y + std::sin(angle) * reach);
                const View& v = p->Now(); const Meets m = Geometry(v, angle, table); ++lines;
                CHECK(std::fabs(std::remainder(v.angle - angle, 6.283185307179586)) < 1e-9);
                if (m.spare < .04) continue;                        // grazes something: either is right
                const double off = Far(m.at, v.aimEnd); if (off > worstPlace) worstPlace = off;
                CHECK(v.aimBall == m.ball && v.aimHits == (m.ball >= 0) && off < (m.ball >= 0 ? .1 : .5));     // along a cushion a hair makes much
                if (v.aimBall >= 0) {
                    const Point b = v.balls[v.aimBall].at, to = v.aimBallTo; const double len = Far(b, to);
                    CHECK(len > .5 ? std::fabs((to.x - b.x) * (b.y - m.at.y) - (to.y - b.y) * (b.x - m.at.x)) / len < .1 : true);
                    CHECK(to.x >= kTableX - 1e-9 && to.x <= kTableX + 560 + 1e-9 && to.y >= kTableY - 1e-9 && to.y <= kTableY + 280 + 1e-9);
                }
            }
            // The shot itself, with the last angle and any power
            const View aimed = p->Now(); const double power = turn ? r.In(.06, 1) : 1;
            Pull(*p, angle, power); const View pulled = p->Now();
            CHECK(pulled.pulling && std::fabs(pulled.power - power) < .001 && pulled.angle == p->Now().angle);
            const Point c = p->Now().balls[0].at; p->TakeHappened();
            p->MouseUp(c.x + std::cos(angle) * (200 - 140 * power), c.y + std::sin(angle) * (200 - 140 * power));
            ++shots; CHECK(p->Now().phase == Phase::Rolling && p->Now().aimBall == -1);
            std::vector<Happened> h = p->TakeHappened(); CHECK(h.size() == 1 && h[0].what == What::Shot);
            h.clear(); Point last = cue;
            std::vector<Point> way; if (pulled.aimBall >= 0) way.push_back(pulled.aimEnd);      // of the cue ball after the contact
            while (p->Now().phase == Phase::Rolling && h.empty()) { last = p->Now().balls[0].at; p->Advance(.01); h = p->TakeHappened(); if (!h.empty() && h[0].what == What::TurnChanged) h.clear(); if (p->Now().phase != Phase::Rolling) break; }
            const bool met = !h.empty() && (h[0].what == What::BallHit || h[0].what == What::Cushion || h[0].what == What::CuePotted);
            if (met) {
                ++reached;
                if (h[0].what == What::BallHit) {
                    const int b = h[0].ball; CHECK(pulled.aimHits && pulled.aimBall == b);
                    const Point o = start.balls[b].at, meet = {(pulled.aimEnd.x + o.x) / 2, (pulled.aimEnd.y + o.y) / 2};
                    worstReal = std::fmax(worstReal, Far(meet, h[0].at)); CHECK(Far(meet, h[0].at) < 2e-5);        // rounded to 1/65536 px
                    if (aimed.aimBall == b) worstChange = std::fmax(worstChange, Far(aimed.aimEnd, pulled.aimEnd));
                    if (p->Now().phase == Phase::Rolling && p->Now().balls[0].in) way.push_back(p->Now().balls[0].at);
                    bool alone = h.size() == 1; std::vector<Happened> n; Happened next{What::Shot};
                    if (h.size() == 1) {                            // where the ball that was hit goes, until something else happens
                        Point at = p->Now().balls[b].at;
                        while (p->Now().phase == Phase::Rolling && Far(o, at) < 40) { p->Advance(.01); n = p->TakeHappened(); if (alone && n.size() == 1) next = n[0]; alone = alone && n.empty(); if (alone && p->Now().phase == Phase::Rolling) way.push_back(p->Now().balls[0].at); if (!n.empty()) break; at = p->Now().balls[b].at; }
                        const double len = Far(o, pulled.aimBallTo), gone = Far(o, at);
                        if (len > 1 && gone > .01) {
                            ++other; const double side = std::fabs((at.x - o.x) * (pulled.aimBallTo.y - o.y) - (at.y - o.y) * (pulled.aimBallTo.x - o.x)) / len;
                            worstSide = std::fmax(worstSide, side); CHECK(side < .02 && (at.x - o.x) * (pulled.aimBallTo.x - o.x) + (at.y - o.y) * (pulled.aimBallTo.y - o.y) > 0);
                        }
                    }
                    // The end of the cue ball's line lies on its way. What it met later inside a tick is not seen here, so only as long as nothing did.
                    for (int k = 0; alone && k < 60 && p->Now().phase == Phase::Rolling; ++k) { p->Advance(.01); n = p->TakeHappened(); if (n.size() == 1) next = n[0]; if (!n.empty() || p->Now().phase != Phase::Rolling) break; way.push_back(p->Now().balls[0].at); }
                    double length = 0, off = 1e9; const Point end = pulled.aimCueTo; CHECK(Far(pulled.aimEnd, end) < 80.01);
                    for (size_t k = 1; k < way.size(); ++k) {
                        const Point s = way[k - 1], e = way[k]; const double l = Far(s, e); length += l;
                        const double part = l > 0 ? std::fmin(1, std::fmax(0, ((end.x - s.x) * (e.x - s.x) + (end.y - s.y) * (e.y - s.y)) / (l * l))) : 0;
                        off = std::fmin(off, Far(end, {s.x + (e.x - s.x) * part, s.y + (e.y - s.y) * part}));
                    }
                    if (length > 81) { ++cueLines; worstCue = std::fmax(worstCue, off); CHECK(off < .001); }
                    else if (next.what == What::Cushion && next.ball == 0 && off > .001 && std::fabs(Far(end, next.at) - 9) < .01) ++cueStops;       // the line ends at the cushion
                } else CHECK(!pulled.aimHits && pulled.aimBall == -1 && Far(h[0].at, pulled.aimEnd) < 45);
            } else {                                                // too soft: it stopped on the line, before its end
                const double gone = Far(cue, last); CHECK(gone < Far(cue, pulled.aimEnd) + .1);
                CHECK(std::fabs((last.x - cue.x) * std::sin(angle) - (last.y - cue.y) * std::cos(angle)) < .02);
            }
            Roll(*p);
        }
    }
    std::printf("%d tables, %d lines, %d shots, %d reached something, %d second lines\n", tables, lines, shots, reached, other);
    std::printf("worst: line to geometry %.4f px, line to the real hit %.7f px, before to after pulling %.4f px, way of the other ball %.4f px, end of the cue ball's line %.5f px off its way in %d shots, %d end at a cushion\n", worstPlace, worstReal, worstChange, worstSide, worstCue, cueLines, cueStops);
    CHECK(cueLines > 200 && cueStops > 20);
    CHECK(reached > shots / 2 && other > 1000);

    p->SetTuning({});
    // On a free table: a full hit at speed leaves the cue ball almost where it is, a half hit sends it off to the side
    Begin(*p, 1, 0);
    { const Point o = p->Now().balls[1].at, q = p->Now().balls[0].at; const double to = std::atan2(o.y - q.y, o.x - q.x), thin = std::asin(16 / Far(o, q));
      p->MouseMove(q.x + 200 * std::cos(to + thin), q.y + 200 * std::sin(to + thin)); const View& v = p->Now(); CHECK(v.aimBall == 1 && v.aimCueTo.y > v.aimEnd.y + 5 && v.aimBallTo.y < o.y);
      p->MouseMove(q.x + 200 * std::cos(to), q.y + 200 * std::sin(to)); CHECK(Far(p->Now().aimEnd, p->Now().aimCueTo) < 12); }

    // Close to the ball the aim stands still, and it does not turn while pulling
    Begin(*p, 1, 0); const Point c = p->Now().balls[0].at;
    p->MouseMove(c.x + 100, c.y + 40); const double was = p->Now().angle;
    for (int k = 0; k < 500; ++k) { p->MouseMove(c.x + r.In(-8, 8), c.y + r.In(-8, 8)); CHECK(p->Now().angle == was); }
    p->MouseMove(c.x, c.y); CHECK(p->Now().angle == was);
    p->MouseMove(c.x - 100, c.y); CHECK(std::fabs(std::fabs(p->Now().angle) - 3.14159265) < 1e-6);
    p->MouseMove(c.x + 100, c.y + 40); p->MouseDown(c.x + 100, c.y + 40);
    for (int k = 0; k < 500; ++k) { p->MouseMove(r.In(0, 800), r.In(0, 600)); CHECK(p->Now().angle == was && p->Now().pulling); }
    p->CancelPull(); CHECK(!p->Now().pulling && p->Now().phase == Phase::Aiming);
    return Done();
}
