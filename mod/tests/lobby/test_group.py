"""The prime in src/lobby.cpp: is it group 15 of RFC 3526, by its formula, and a safe prime?

    python -I tests/lobby/test_group.py
"""
import os
import random
import re

HERE = os.path.dirname(os.path.abspath(__file__))


def pi_times(bits):
    """floor(2^bits * pi), by Machin's formula with whole numbers."""
    guard = 64
    one = 1 << (bits + guard)

    def atan_inverse(x):
        total = term = one // x
        n, sign = 1, -1
        while term:
            term //= x * x
            n += 2
            total += sign * (term // n)
            sign = -sign
        return total
    return (4 * (4 * atan_inverse(5) - atan_inverse(239))) >> guard


def is_prime(n, rounds=24):
    d, s = n - 1, 0
    while d % 2 == 0:
        d, s = d // 2, s + 1
    rnd = random.Random(1)
    for _ in range(rounds):
        x = pow(rnd.randrange(2, n - 2), d, n)
        if x in (1, n - 1):
            continue
        for _ in range(s - 1):
            x = x * x % n
            if x == n - 1:
                break
        else:
            return False
    return True


def prime():
    with open(os.path.join(HERE, "..", "..", "src", "lobby.cpp"), encoding="utf-8") as f:
        text = f.read()
    text = text[text.index("kPrime[] ="):]
    return int("".join(re.findall(r'"([0-9A-F]+)"', text[:text.index(";")])), 16)


if __name__ == "__main__":
    p = prime()
    assert p == 2 ** 3072 - 2 ** 3008 - 1 + 2 ** 64 * (pi_times(2942) + 1690314)
    assert is_prime(p) and is_prime((p - 1) // 2)
    print("the prime is right")
