import math
import struct
import wave
import os

OUTPUT_DIR = r"C:\ai pro\rea\bkey_modern\sounds"
SAMPLE_RATE = 44100

def generate_wave(filename, duration_sec, freq_fn, volume=0.7, harmonics=(1.0, 0.3, 0.1)):
    """
    freq_fn(t_ratio): returns base frequency at time t (where t_ratio is 0.0 to 1.0)
    harmonics: relative amplitude of [1st harmonic (base), 2nd harmonic, 3rd harmonic]
    """
    num_samples = int(SAMPLE_RATE * duration_sec)
    samples = []
    
    phase = 0.0
    for i in range(num_samples):
        t_ratio = i / float(num_samples)
        t_sec = i / float(SAMPLE_RATE)
        
        freq = freq_fn(t_ratio)
        phase += 2.0 * math.pi * freq / SAMPLE_RATE
        
        # Envelope: Fast attack (first 5ms), exponential decay
        attack_len = 0.005
        if t_sec < attack_len:
            env = t_sec / attack_len
        else:
            decay_rate = 6.0  # higher = faster decay
            env = math.exp(-decay_rate * (t_sec - attack_len) / duration_sec)
            
        # Combine harmonics
        val = 0.0
        norm = sum(harmonics)
        for h_idx, h_amp in enumerate(harmonics, start=1):
            val += (h_amp / norm) * math.sin(phase * h_idx)
            
        sample_val = int(val * env * volume * 32767.0)
        sample_val = max(-32768, min(32767, sample_val))
        samples.append(sample_val)
        
    filepath = os.path.join(OUTPUT_DIR, filename)
    with wave.open(filepath, 'w') as wav:
        wav.setnchannels(1)        # mono
        wav.setsampwidth(2)        # 16-bit
        wav.setframerate(SAMPLE_RATE)
        data = struct.pack('<' + 'h' * len(samples), *samples)
        wav.writeframes(data)
    print(f"Generated: {filename} ({duration_sec*1000:.0f}ms, {os.path.getsize(filepath)} bytes)")

def make_chime(filename, notes, duration_sec=0.22, volume=0.75):
    """
    notes: list of (start_ratio, end_ratio, freq)
    Plays a multi-note chime / arpeggio.
    """
    num_samples = int(SAMPLE_RATE * duration_sec)
    samples = [0.0] * num_samples
    
    for start_r, end_r, freq in notes:
        start_idx = int(start_r * num_samples)
        end_idx = int(end_r * num_samples)
        sub_len = end_idx - start_idx
        phase = 0.0
        
        for i in range(sub_len):
            idx = start_idx + i
            if idx >= num_samples:
                break
            t_sec = i / float(SAMPLE_RATE)
            phase += 2.0 * math.pi * freq / SAMPLE_RATE
            
            # Note envelope
            att = 0.004
            if t_sec < att:
                env = t_sec / att
            else:
                env = math.exp(-7.0 * t_sec / (sub_len / float(SAMPLE_RATE)))
                
            val = (0.7 * math.sin(phase) + 0.25 * math.sin(phase * 2) + 0.05 * math.sin(phase * 3)) * env
            samples[idx] += val
            
    # Normalize & write
    max_amp = max(abs(s) for s in samples) if any(samples) else 1.0
    if max_amp < 0.001: max_amp = 1.0
    
    int_samples = []
    for s in samples:
        norm_s = (s / max_amp) * volume
        ival = int(norm_s * 32767.0)
        ival = max(-32768, min(32767, ival))
        int_samples.append(ival)
        
    filepath = os.path.join(OUTPUT_DIR, filename)
    with wave.open(filepath, 'w') as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(SAMPLE_RATE)
        data = struct.pack('<' + 'h' * len(int_samples), *int_samples)
        wav.writeframes(data)
    print(f"Generated chime: {filename} ({duration_sec*1000:.0f}ms, {os.path.getsize(filepath)} bytes)")

# 1. 啟用點字 (TurnOn): 愉悅上揚的三連音 (C5 -> E5 -> G5)
make_chime("turn_on.wav", [
    (0.00, 0.45, 523.25),  # C5
    (0.25, 0.70, 659.25),  # E5
    (0.50, 1.00, 783.99),  # G5
], duration_sec=0.20, volume=0.8)

# 2. 停用點字 (TurnOff): 柔和下降的雙音 (G5 -> C5)
make_chime("turn_off.wav", [
    (0.00, 0.55, 783.99),  # G5
    (0.35, 1.00, 523.25),  # C5
], duration_sec=0.18, volume=0.75)

# 3. 中文模式 (ChineseMode): 清澈高雅的木琴高雙音 (A5 -> C6)
make_chime("mode_chinese.wav", [
    (0.00, 0.55, 880.00),   # A5
    (0.28, 1.00, 1046.50),  # C6
], duration_sec=0.14, volume=0.8)

# 4. 英文模式 (EnglishMode): 俐落現代的電子雙音 (F#5 -> B5)
make_chime("mode_english.wav", [
    (0.00, 0.50, 739.99),  # F#5
    (0.25, 1.00, 987.77),  # B5
], duration_sec=0.13, volume=0.75)

# 5. 輸入成功 (Success): 極短清脆靈動的單音 chime (C6 高音水滴)
make_chime("success.wav", [
    (0.00, 1.00, 1046.50), # C6
], duration_sec=0.08, volume=0.8)

# 6. 點字擊鍵 (KeyChord): 輕微溫和的木質觸發點擊音 (25ms)
def key_chord_freq(t):
    return 600.0 - 250.0 * t
generate_wave("key_chord.wav", 0.035, key_chord_freq, volume=0.4, harmonics=(0.9, 0.1, 0.05))

# 7. 開啟打字朗讀 (ReadTypingOn): 輕快上揚的語音鐘音 (E5 -> G#5 -> B5)
make_chime("read_on.wav", [
    (0.00, 0.45, 659.25),  # E5
    (0.22, 0.68, 830.61),  # G#5
    (0.45, 1.00, 987.77),  # B5
], duration_sec=0.18, volume=0.8)

# 8. 關閉打字朗讀 (ReadTypingOff): 溫和下降的語音收尾音 (B5 -> G#5 -> E5)
make_chime("read_off.wav", [
    (0.00, 0.45, 987.77),  # B5
    (0.22, 0.68, 830.61),  # G#5
    (0.45, 1.00, 659.25),  # E5
], duration_sec=0.18, volume=0.75)

print("All audio files generated successfully!")
