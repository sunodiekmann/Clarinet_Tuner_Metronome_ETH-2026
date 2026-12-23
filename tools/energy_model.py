#!/usr/bin/env python3
"""Energy calculation for the report (Stage 8). Prints all tables as Markdown.

Usage: energy_model.py

Inputs: measured cycles (see 04_RESULTS.md) and STM32L476 datasheet currents (DS10198 Rev 8,
typical values at 25 degC). Nothing here is a measured current.

Model 1 = assignment model: P_active = 0.5 mW/MHz * f, P_sleep = 15 uW.
Model 2 = datasheet model: Run / Sleep / Stop 2 currents + clocks of the enabled peripherals.
"""

# ==== Measured on the board ==================================================

SYSCLK = 32768 * 122 * 20            # Hz, crystal-locked (79.954 MHz).
HOP_CYC = 2048 * 152 * 32            # SYSCLK cycles per hop (2048 samples).
ALGO = {"A": 528.4e3, "B": 1396.3e3}    # Algorithm only, mean per window (final_1_tones.log).
ACTIVE = {"A": 694.6e3, "B": 1559.6e3}  # Total active per hop, normal mode (final_1_active_time.log).
METRO_ACTIVE = 0.00253               # CPU active share with the metronome running ...
IDLE_ACTIVE = 0.00251                # ... and awake but idle (1 kHz RTOS tick).

# ==== Assignment model =======================================================

P_ACT = 0.5e-3 * 80                  # W at 80 MHz.
P_SLP = 15e-6                        # W

# ==== Datasheet model ========================================================

VDD = 3.3
I_STOP2 = 1.77e-6                    # Table 45, RTC on LSE quartz, between 3.0 V (1.67) and 3.6 V (1.87).

# Name: (f in MHz, range, Run mA (Table 27), Sleep mA (Table 42), DFSDM clock divider).
# 24 MHz in range 2 is interpolated between the 16 and 26 MHz rows.
CLOCKS = {
    "80 MHz (R1)": (80, 1, 10.2, 2.96, 32),
    "48 MHz (R1)": (48, 1, 6.28, 1.88, 19),
    "24 MHz (R1)": (24, 1, 3.21, 1.01, 10),
    "24 MHz (R2)": (24, 2, 1.83 + 0.8 * (2.88 - 1.83), 0.61 + 0.8 * (0.92 - 0.61), 10),
    "16 MHz (R2)": (16, 2, 1.83, 0.61, 6),
}

# Table 51 in uA/MHz, (range 1, range 2):
PERIPH_AUDIO = {"DFSDM1": (5.6, 4.6), "DMA1": (1.4, 1.3)}
PERIPH_OTHER = {  # Clocks our firmware also leaves on, in Sleep too.
    "GPIOA": (4.8, 3.8), "GPIOB": (4.8, 4.0), "GPIOC": (4.5, 3.8), "GPIOH": (0.7, 0.6),
    "SPI2": (1.8, 1.6), "USART2": (4.1 + 1.4, 3.6 + 1.1), "TIM2": (6.8, 5.7), "TIM3": (5.4, 4.6),
    "TIM4": (5.2, 4.4), "TIM5": (6.5, 5.5), "PWR": (0.5, 0.5), "SYSCFG": (0.6, 0.4),
    "APB1 bridge": (0.9, 0.7), "APB2 bridge": (1.0, 0.9),
}


def periph_ma(f, rng, groups):
    return sum(v[rng - 1] for g in groups for v in g.values()) * f / 1000


def datasheet_power(clock, groups):
    """Run and Sleep power in W."""
    f, rng, run, slp, _ = CLOCKS[clock]
    p = periph_ma(f, rng, groups)
    return (run + p) * 1e-3 * VDD, (slp + p) * 1e-3 * VDD


AS_BUILT = (PERIPH_AUDIO, PERIPH_OTHER)
LEAN = (PERIPH_AUDIO,)


def main():
    t_hop = HOP_CYC / SYSCLK
    print(f"hop = {t_hop * 1e3:.2f} ms, {1 / t_hop:.2f} hops/s\n")

    print("### Model 1 (assignment): one hop\n")
    print("| Quantity | A | B |\n|---|---|---|")
    rows = {k: {} for k in ("t_alg", "e_alg", "t_act", "e_act", "t_slp", "e_slp", "e_tot", "p_avg")}
    for name, cyc in ALGO.items():
        t_alg, t_act = cyc / SYSCLK, ACTIVE[name] / SYSCLK
        t_slp = t_hop - t_act
        e = P_ACT * t_act + P_SLP * t_slp
        for key, val in (("t_alg", t_alg * 1e3), ("e_alg", P_ACT * t_alg * 1e6), ("t_act", t_act * 1e3),
                         ("e_act", P_ACT * t_act * 1e6), ("t_slp", t_slp * 1e3), ("e_slp", P_SLP * t_slp * 1e6),
                         ("e_tot", e * 1e6), ("p_avg", e / t_hop * 1e3)):
            rows[key][name] = val
    labels = {"t_alg": "Processing time [ms]", "e_alg": "Processing energy [uJ]", "t_act": "Total active time [ms]",
              "e_act": "Active energy [uJ]", "t_slp": "Sleep time [ms]", "e_slp": "Sleep energy [uJ]",
              "e_tot": "**Total energy per hop [uJ]**", "p_avg": "**Average power = energy per second [mW = mJ/s]**"}
    for key, label in labels.items():
        print(f"| {label} | " + " | ".join(f"{rows[key][n]:.2f}" for n in ALGO) + " |")
    e = rows["e_tot"]
    print(f"\nB/A total = {e['B'] / e['A']:.2f}, processing only = {ALGO['B'] / ALGO['A']:.2f}\n")

    print("### Model 2 (datasheet): tuner power over the clock frequency\n")
    print("| SYSCLK | hop [ms] | CPU load A / B | as built: A / B [mW] | B/A | lean clocks: A / B [mW] | B/A |")
    print("|---|---|---|---|---|---|---|")
    for clock, (f, _, _, _, div) in CLOCKS.items():
        cyc_hop = 2048 * 152 * div   # Cycles per hop at this DFSDM divider.
        duty = {n: ACTIVE[n] / cyc_hop for n in "AB"}
        cells = []
        for groups in (AS_BUILT, LEAN):
            run, slp = datasheet_power(clock, groups)
            p = {n: (run * duty[n] + slp * (1 - duty[n])) * 1e3 for n in "AB"}
            cells.append(f"{p['A']:.1f} / {p['B']:.1f} | {p['B'] / p['A']:.2f}")
        print(f"| {clock} | {cyc_hop / f / 1e3:.1f} | {duty['A'] * 100:.1f} / {duty['B'] * 100:.1f} % | "
              + " | ".join(cells) + " |")
    run, slp = datasheet_power("80 MHz (R1)", AS_BUILT)
    print(f"\nAs built, 80 MHz: Run {run * 1e3:.1f} mW, Sleep {slp * 1e3:.1f} mW "
          f"(peripheral clocks {periph_ma(80, 1, AS_BUILT):.2f} mA), Stop 2 {I_STOP2 * VDD * 1e6:.1f} uW\n")

    print("### Session: 10 min tuner + 30 min metronome + 20 min not used\n")
    print("| Model | Tuner A / B [J] | Metronome [J] | 20 min Stop 2 [J] | Total A / B [J] | "
          "20 min awake instead of Stop 2 [J] |\n|---|---|---|---|---|---|")
    for label, p_act, p_slp, p_stop in (("1 assignment", P_ACT, P_SLP, P_SLP),
                                        ("2 datasheet, as built", run, slp, I_STOP2 * VDD)):
        duty = {n: ACTIVE[n] / HOP_CYC for n in "AB"}
        mix = lambda d: p_act * d + p_slp * (1 - d)
        tuner = {n: mix(duty[n]) * 600 for n in "AB"}
        metro, stop, awake = mix(METRO_ACTIVE) * 1800, p_stop * 1200, mix(IDLE_ACTIVE) * 1200
        print(f"| {label} | {tuner['A']:.2f} / {tuner['B']:.2f} | {metro:.2f} | {stop:.3f} | "
              f"{tuner['A'] + metro + stop:.2f} / {tuner['B'] + metro + stop:.2f} | {awake:.2f} |")


if __name__ == "__main__":
    main()
