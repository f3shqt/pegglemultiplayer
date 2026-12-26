// rules.cpp as it is, and a look into its table: an effect that is only planned must not pass the bench.
#include "../src/chaos/rules.cpp"

bool Written(uint8_t effect, uint8_t ability) {     // ability: 0 none, else as in Saved::now
    using namespace pvp::chaos;
    if (effect < EffectCount && kParts[effect] == &kNothing) return false;
    for (size_t i = 0; i < kAbilityCount; ++i)
        if (ability >> i & 1 && kAbilities[i] == &kNothing) return false;
    return true;
}
