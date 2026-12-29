#pragma once

// type: 0 peak, 1 low shelf, 2 high shelf, 3 low pass, 4 high pass, 5 notch.
// channel: 0 stereo, 1 left, 2 right. Frequencies in Hz, gains in dB.
struct EQBand { int type; double hz, db, q; bool enabled; int channel; };
struct EQConfig { double preamp; int count; EQBand bands[32]; };

inline bool validEQ(const EQConfig&) noexcept;
inline double responseDB(const EQConfig&, double hz, int channel) noexcept;
inline double autoPreamp(const EQConfig&) noexcept;
