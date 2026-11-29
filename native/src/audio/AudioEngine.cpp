#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "westgate/AudioEngine.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>

#if defined(__has_include)
#if __has_include("miniaudio.h")
#define WESTGATE_HAS_MINIAUDIO 1
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#endif
#endif

namespace westgate {

struct AudioEngine::Impl {
#ifdef WESTGATE_HAS_MINIAUDIO
  ma_device device{};
#endif
  bool deviceStarted = false;
};

AudioEngine::~AudioEngine() {
  shutdown();
}

void AudioEngine::dataCallback(void* rawDevice, void* output, const void* /*input*/, uint32_t frameCount) {
#ifdef WESTGATE_HAS_MINIAUDIO
  auto* dev = static_cast<ma_device*>(rawDevice);
  auto* self = static_cast<AudioEngine*>(dev->pUserData);
  if (self) self->mixSamples(static_cast<float*>(output), frameCount);
#else
  (void)rawDevice;
  std::memset(output, 0, frameCount * 2 * sizeof(float));
#endif
}

bool AudioEngine::init() {
  if (initialized_) return true;
  grains_.resize(112);
  for (auto& g : grains_) g.phase = g.duration + 1.0;

  impl_ = new Impl();
#ifdef WESTGATE_HAS_MINIAUDIO
  ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
  cfg.playback.format = ma_format_f32;
  cfg.playback.channels = 2;
  cfg.sampleRate = 48000;
  cfg.dataCallback = reinterpret_cast<ma_device_data_proc>(&AudioEngine::dataCallback);
  cfg.pUserData = this;

  if (ma_device_init(nullptr, &cfg, &impl_->device) == MA_SUCCESS) {
    sampleRate_ = static_cast<double>(impl_->device.sampleRate);
    if (ma_device_start(&impl_->device) == MA_SUCCESS) {
      impl_->deviceStarted = true;
    } else {
      ma_device_uninit(&impl_->device);
    }
  }
#endif
  initialized_ = true;
  return true;
}

void AudioEngine::shutdown() {
  if (!impl_) return;
#ifdef WESTGATE_HAS_MINIAUDIO
  if (impl_->deviceStarted) {
    ma_device_uninit(&impl_->device);
    impl_->deviceStarted = false;
  }
#endif
  delete impl_;
  impl_ = nullptr;
  initialized_ = false;
}

void AudioEngine::setListener(const glm::vec3& pos, float yawRad) {
  listenerX_.store(pos.x, std::memory_order_relaxed);
  listenerY_.store(pos.y, std::memory_order_relaxed);
  listenerZ_.store(pos.z, std::memory_order_relaxed);
  listenerYaw_.store(yawRad, std::memory_order_relaxed);
}

void AudioEngine::setAssetsRoot(const std::string& publicRoot) {
  std::lock_guard<std::mutex> lk(streamMutex_);
  assetsRoot_ = publicRoot;
}

bool AudioEngine::decodeAudioFileToStereo(const std::string& fullPath, uint32_t targetSampleRate, std::vector<float>& outStereoFrames) {
  outStereoFrames.clear();
#ifdef WESTGATE_HAS_MINIAUDIO
  if (!std::filesystem::exists(fullPath)) return false;
  ma_decoder_config dcfg = ma_decoder_config_init(ma_format_f32, 2, targetSampleRate > 0 ? targetSampleRate : 48000u);
  ma_decoder dec{};
  if (ma_decoder_init_file(fullPath.c_str(), &dcfg, &dec) != MA_SUCCESS) {
    return false;
  }
  constexpr ma_uint64 kChunkFrames = 4096;
  std::vector<float> temp(kChunkFrames * 2);
  while (true) {
    ma_uint64 framesRead = 0;
    const ma_result r = ma_decoder_read_pcm_frames(&dec, temp.data(), kChunkFrames, &framesRead);
    if (framesRead > 0) {
      outStereoFrames.insert(outStereoFrames.end(), temp.begin(), temp.begin() + static_cast<size_t>(framesRead * 2));
    }
    if (r != MA_SUCCESS || framesRead < kChunkFrames) break;
  }
  ma_decoder_uninit(&dec);
  return !outStereoFrames.empty();
#else
  (void)fullPath;
  (void)targetSampleRate;
  return false;
#endif
}

std::shared_ptr<const AudioEngine::DecodedClip> AudioEngine::loadOrGetClip(const std::string& relPath) {
  if (relPath.empty()) return nullptr;
  std::string rootCopy;
  {
    std::lock_guard<std::mutex> lk(streamMutex_);
    auto it = clipCache_.find(relPath);
    if (it != clipCache_.end()) return it->second;
    rootCopy = assetsRoot_;
  }

  std::filesystem::path fullPath = relPath;
  if (!std::filesystem::exists(fullPath) && !rootCopy.empty()) {
    fullPath = std::filesystem::path(rootCopy) / relPath;
  }
  if (!std::filesystem::exists(fullPath)) {
    fullPath = std::filesystem::path("public") / relPath;
  }

  auto decoded = std::make_shared<DecodedClip>();
  const uint32_t sr = static_cast<uint32_t>(std::max(8000.0, sampleRate_));
  if (!decodeAudioFileToStereo(fullPath.string(), sr, decoded->stereoSamples)) {
    return nullptr;
  }

  std::lock_guard<std::mutex> lk(streamMutex_);
  if (clipCache_.size() > 64) {
    clipCache_.clear();
  }
  clipCache_[relPath] = decoded;
  return decoded;
}

bool AudioEngine::playVoiceClip(const std::string& relPath, float gain) {
  auto clip = loadOrGetClip(relPath);
  if (!clip) return false;
  std::lock_guard<std::mutex> lk(streamMutex_);
  activeVoice_ = std::move(clip);
  voiceFrameCursor_ = 0;
  voiceGain_ = std::clamp(gain, 0.0f, 1.5f);
  voicePan_ = 0.0f;
  return true;
}

bool AudioEngine::playSpatialComms(const std::string& relPath, const glm::vec3& worldPos, float gain) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 78.0f, att, pan);
  if (att <= 0.02f) return false;
  auto clip = loadOrGetClip(relPath);
  if (!clip) return false;
  std::lock_guard<std::mutex> lk(streamMutex_);
  activeComms_ = std::move(clip);
  commsFrameCursor_ = 0;
  commsGain_ = std::clamp(gain * att, 0.0f, 1.4f);
  commsPan_ = pan;
  return true;
}

void AudioEngine::playSpatialNpcVoice(
  const glm::vec3& worldPos,
  float pitchScale,
  NpcVoiceTone tone,
  uint32_t phraseSeed
) {
  float att = 1.0f, pan = 0.0f;
  const float maxHearDist = (tone == NpcVoiceTone::AggressiveShout || tone == NpcVoiceTone::TerrifiedScream) ? 38.0f : 26.0f;
  computeSpatial(worldPos, maxHearDist, att, pan);
  if (att <= 0.025f) return;

  const double baseF0 = std::clamp(static_cast<double>(pitchScale), 0.68, 1.55) * 138.0;
  uint32_t rng = phraseSeed * 747796405u + 2891336453u;
  auto nextU01 = [&]() -> double {
    rng = rng * 1664525u + 1013904223u;
    return static_cast<double>((rng >> 8) & 0xFFFFu) / 65535.0;
  };

  int syllables = 4;
  double sylDur = 0.095;
  double gapDur = 0.026;
  float toneGain = 0.24f;
  float breathMix = 0.06f;

  switch (tone) {
    case NpcVoiceTone::CalmChat:
      syllables = 3 + static_cast<int>(rng % 3u);
      sylDur = 0.092; gapDur = 0.028; toneGain = 0.17f; breathMix = 0.05f;
      break;
    case NpcVoiceTone::FriendlyGreet:
      syllables = 3 + static_cast<int>(rng % 3u);
      sylDur = 0.100; gapDur = 0.022; toneGain = 0.23f; breathMix = 0.04f;
      break;
    case NpcVoiceTone::SarcasticQuip:
      syllables = 4 + static_cast<int>(rng % 3u);
      sylDur = 0.098; gapDur = 0.030; toneGain = 0.22f; breathMix = 0.06f;
      break;
    case NpcVoiceTone::AnnoyedSnap:
      syllables = 3 + static_cast<int>(rng % 3u);
      sylDur = 0.088; gapDur = 0.020; toneGain = 0.27f; breathMix = 0.09f;
      break;
    case NpcVoiceTone::AggressiveShout:
      syllables = 4 + static_cast<int>(rng % 3u);
      sylDur = 0.102; gapDur = 0.018; toneGain = 0.34f; breathMix = 0.13f;
      break;
    case NpcVoiceTone::TerrifiedScream:
      syllables = 2 + static_cast<int>(rng % 2u);
      sylDur = 0.165; gapDur = 0.024; toneGain = 0.33f; breathMix = 0.14f;
      break;
    case NpcVoiceTone::PainGrunt:
      syllables = 2;
      sylDur = 0.115; gapDur = 0.016; toneGain = 0.31f; breathMix = 0.16f;
      break;
    case NpcVoiceTone::ImpressedHype:
      syllables = 4 + static_cast<int>(rng % 2u);
      sylDur = 0.105; gapDur = 0.022; toneGain = 0.26f; breathMix = 0.05f;
      break;
  }

  static constexpr double kVowelFormants[6] = {520.0, 730.0, 440.0, 640.0, 860.0, 380.0};
  double cursorDelay = 0.0;
  for (int si = 0; si < syllables; ++si) {
    const double u0 = nextU01();
    const double u1 = nextU01();
    double fStart = baseF0 * (0.92 + 0.18 * u0);
    double fEnd   = baseF0 * (0.88 + 0.20 * u1);

    if (tone == NpcVoiceTone::FriendlyGreet || tone == NpcVoiceTone::ImpressedHype) {
      fStart *= (1.0 + 0.06 * si);
      fEnd   = fStart * 1.14;
    } else if (tone == NpcVoiceTone::SarcasticQuip) {
      fEnd = fStart * ((si == syllables - 1) ? 0.80 : 0.94);
    } else if (tone == NpcVoiceTone::AggressiveShout) {
      fStart *= (si == 0 ? 1.18 : 1.06);
      fEnd   = fStart * 0.88;
    } else if (tone == NpcVoiceTone::TerrifiedScream) {
      fStart *= (si == 0 ? 1.42 : 1.56);
      fEnd   = fStart * (si == 0 ? 1.24 : 0.86);
    } else if (tone == NpcVoiceTone::PainGrunt) {
      fStart *= 0.92;
      fEnd   = fStart * 0.72;
    }

    const double dur = sylDur * (0.82 + 0.36 * u1);
    ActiveGrain g{};
    g.phase = -cursorDelay;
    g.duration = dur;
    g.freq = fStart;
    g.endFreq = fEnd;
    g.formantFreq = kVowelFormants[(rng >> 5) % 6] * std::clamp(static_cast<double>(pitchScale), 0.82, 1.25);
    g.gain = toneGain * att * static_cast<float>(si == 0 ? 1.05 : (0.85 + 0.15 * u0));
    g.noiseMix = breathMix;
    g.pan = pan;
    g.isVoice = true;
    g.rng = rng ^ static_cast<uint32_t>(si * 0x9E3779B9u);
    pushGrain(g);
    cursorDelay += dur + gapDur * (0.75 + 0.5 * u0);
  }
}

bool AudioEngine::playMusicTrack(const std::string& relPath, float gain, bool loop) {
  {
    std::lock_guard<std::mutex> lk(streamMutex_);
    if (activeMusic_ && activeMusicPath_ == relPath) {
      musicGain_ = std::clamp(gain, 0.0f, 1.0f);
      musicLoop_ = loop;
      return true;
    }
  }
  auto clip = loadOrGetClip(relPath);
  if (!clip) return false;
  std::lock_guard<std::mutex> lk(streamMutex_);
  activeMusic_ = std::move(clip);
  activeMusicPath_ = relPath;
  musicFrameCursor_ = 0;
  musicGain_ = std::clamp(gain, 0.0f, 1.0f);
  musicLoop_ = loop;
  return true;
}

void AudioEngine::stopMusicTrack() {
  std::lock_guard<std::mutex> lk(streamMutex_);
  activeMusic_.reset();
  activeMusicPath_.clear();
  musicFrameCursor_ = 0;
}

bool AudioEngine::isVoicePlaying() const {
  std::lock_guard<std::mutex> lk(streamMutex_);
  return activeVoice_ != nullptr && voiceFrameCursor_ < activeVoice_->frameCount();
}

void AudioEngine::computeSpatial(const glm::vec3& worldPos, float maxDist, float& outGain, float& outPan) const {
  const glm::vec3 lp(
    listenerX_.load(std::memory_order_relaxed),
    listenerY_.load(std::memory_order_relaxed),
    listenerZ_.load(std::memory_order_relaxed)
  );
  const glm::vec3 d = worldPos - lp;
  const float dist = glm::length(d);
  if (dist >= maxDist) {
    outGain = 0.0f;
    outPan = 0.0f;
    return;
  }
  const float norm = dist / std::max(1.0f, maxDist);
  outGain = std::clamp((1.0f - norm) * (1.0f - norm), 0.04f, 1.0f);
  if (dist < 0.75f) {
    outPan = 0.0f;
    return;
  }
  const float yaw = listenerYaw_.load(std::memory_order_relaxed);
  const glm::vec2 rightXZ(std::cos(yaw), -std::sin(yaw));
  const glm::vec2 dirXZ = glm::vec2(d.x, d.z) / std::max(0.01f, std::hypot(d.x, d.z));
  outPan = std::clamp(glm::dot(rightXZ, dirXZ), -1.0f, 1.0f);
}

void AudioEngine::pushGrain(const ActiveGrain& g) {
  if (!initialized_ || grains_.empty() || g.gain <= 0.002f) return;
  const uint32_t idx = writeIdx_.fetch_add(1, std::memory_order_relaxed) % static_cast<uint32_t>(grains_.size());
  grains_[idx] = g;
}

void AudioEngine::playFootstep(float intensity, bool inWater, bool onSnow) {
  const uint32_t seed = writeIdx_.load(std::memory_order_relaxed) * 2654435761u + 17u;
  const float jitter = 0.92f + 0.16f * static_cast<float>((seed >> 11) & 0xFF) / 255.0f;
  ActiveGrain g;
  g.phase = 0.0;
  if (inWater) {
    g.duration = 0.15;
    g.freq = 310.0 * jitter;
    g.endFreq = 105.0;
    g.gain = std::clamp(intensity, 0.2f, 1.0f) * 0.22f;
    g.noiseMix = 0.74f;
  } else if (onSnow) {
    // Crisp high-frequency snow crystal crunch + soft low thud
    g.duration = 0.115;
    g.freq = 920.0 * jitter;
    g.endFreq = 260.0;
    g.gain = std::clamp(intensity, 0.2f, 1.0f) * 0.20f;
    g.noiseMix = 0.82f;
  } else {
    g.duration = 0.082;
    g.freq = 165.0 * jitter;
    g.endFreq = 54.0;
    g.gain = std::clamp(intensity, 0.2f, 1.0f) * 0.23f;
    g.noiseMix = 0.34f;
  }
  g.pan = 0.0f;
  g.rng = seed;
  pushGrain(g);
}

void AudioEngine::playImpact(float strength) {
  const uint32_t seed = writeIdx_.load(std::memory_order_relaxed) * 2246822519u + 91u;
  ActiveGrain body;
  body.duration = 0.135;
  body.freq = 195.0;
  body.endFreq = 42.0;
  body.gain = std::clamp(strength, 0.25f, 1.3f) * 0.36f;
  body.noiseMix = 0.38f;
  body.rng = seed;
  pushGrain(body);

  ActiveGrain snap;
  snap.duration = 0.045;
  snap.freq = 780.0;
  snap.endFreq = 220.0;
  snap.gain = std::clamp(strength, 0.25f, 1.3f) * 0.18f;
  snap.noiseMix = 0.65f;
  snap.rng = seed ^ 0x5A5A5A5Au;
  pushGrain(snap);
}

void AudioEngine::playSpatialImpact(const glm::vec3& worldPos, float strength) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 48.0f, att, pan);
  if (att <= 0.01f) return;
  ActiveGrain g;
  g.duration = 0.125;
  g.freq = 185.0;
  g.endFreq = 46.0;
  g.gain = std::clamp(strength, 0.25f, 1.3f) * 0.38f * att;
  g.noiseMix = 0.42f;
  g.pan = pan;
  g.rng = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 2246822519u + 91u);
  pushGrain(g);
}

void AudioEngine::playGunshot(bool suppressed, float pitch) {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 3266489917u + 37u);
  if (suppressed) {
    // Subsonic baffle thwip + crisp reciprocating bolt click
    ActiveGrain thwip;
    thwip.duration = 0.078;
    thwip.freq = 540.0 * pitch;
    thwip.endFreq = 110.0;
    thwip.gain = 0.26f;
    thwip.noiseMix = 0.56f;
    thwip.rng = seed;
    pushGrain(thwip);

    ActiveGrain mech;
    mech.duration = 0.032;
    mech.freq = 1850.0 * pitch;
    mech.endFreq = 920.0;
    mech.gain = 0.12f;
    mech.noiseMix = 0.25f;
    mech.rng = seed + 19u;
    pushGrain(mech);
  } else {
    // Layered supersonic crack + chest punch + urban reflection tail
    ActiveGrain crack;
    crack.duration = 0.048;
    crack.freq = 1280.0 * pitch;
    crack.endFreq = 240.0;
    crack.gain = 0.34f;
    crack.noiseMix = 0.72f;
    crack.rng = seed;
    pushGrain(crack);

    ActiveGrain thump;
    thump.duration = 0.185;
    thump.freq = 230.0 * pitch;
    thump.endFreq = 42.0;
    thump.gain = 0.42f;
    thump.noiseMix = 0.58f;
    thump.rng = seed ^ 0xA531u;
    pushGrain(thump);

    ActiveGrain tail;
    tail.duration = 0.42;
    tail.freq = 165.0;
    tail.endFreq = 68.0;
    tail.gain = 0.14f;
    tail.noiseMix = 0.90f;
    tail.rng = seed ^ 0x9917u;
    pushGrain(tail);
  }
}

void AudioEngine::playWeaponFire(const std::string& weaponId, bool suppressed) {
  if (suppressed) {
    const float p = (weaponId == "pistol" || weaponId == "pistol_sd") ? 1.15f : 0.94f;
    playGunshot(true, p);
    return;
  }
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 3266489917u + 73u);
  if (weaponId == "shotgun") {
    // Massive 12-gauge chest boom + wide street echo
    ActiveGrain boom{0.0, 0.26, 175.0, 32.0, 0.52f, 0.68f, 0.0f, seed};
    ActiveGrain snap{0.0, 0.065, 960.0, 190.0, 0.36f, 0.80f, 0.0f, seed + 11u};
    ActiveGrain echo{0.0, 0.58, 125.0, 52.0, 0.19f, 0.92f, 0.0f, seed + 29u};
    pushGrain(boom);
    pushGrain(snap);
    pushGrain(echo);
  } else if (weaponId == "sniper") {
    // High-caliber .308 supersonic crack + deep canyon echo
    ActiveGrain cannon{0.0, 0.30, 150.0, 28.0, 0.54f, 0.60f, 0.0f, seed};
    ActiveGrain whip{0.0, 0.055, 1680.0, 310.0, 0.38f, 0.66f, 0.0f, seed + 7u};
    ActiveGrain echo{0.0, 0.72, 115.0, 48.0, 0.22f, 0.92f, 0.0f, seed + 43u};
    pushGrain(cannon);
    pushGrain(whip);
    pushGrain(echo);
  } else if (weaponId == "smg") {
    playGunshot(false, 1.24f);
  } else if (weaponId == "pistol" || weaponId == "pistol_sd") {
    playGunshot(false, 1.12f);
  } else {
    playGunshot(false, 0.96f);
  }
}

void AudioEngine::playSpatialGunshot(const glm::vec3& worldPos, bool suppressed, float pitch) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 125.0f, att, pan);
  if (att <= 0.01f) return;
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 3266489917u + 37u);
  ActiveGrain g;
  g.duration = suppressed ? 0.075 : 0.185;
  g.freq = (suppressed ? 440.0 : 290.0) * static_cast<double>(pitch);
  g.endFreq = suppressed ? 95.0 : 46.0;
  g.gain = (suppressed ? 0.24f : 0.42f) * att;
  g.noiseMix = suppressed ? 0.52f : 0.72f;
  g.pan = pan;
  g.rng = seed;
  pushGrain(g);
}

void AudioEngine::playReloadStage(int stage) {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 747796405u + 13u);
  if (stage == 0) {
    // Magazine release catch + polymer/steel slide-out
    pushGrain({0.0, 0.042, 1320.0, 620.0, 0.19f, 0.30f, 0.04f, seed});
    pushGrain({0.0, 0.085, 380.0, 210.0, 0.14f, 0.55f, 0.04f, seed + 5u});
  } else if (stage == 1) {
    // Fresh magazine seat thump + positive steel lock click
    pushGrain({0.0, 0.068, 220.0, 95.0, 0.24f, 0.35f, -0.04f, seed});
    pushGrain({0.0, 0.036, 1740.0, 1180.0, 0.20f, 0.22f, -0.04f, seed + 9u});
  } else {
    // Charging handle / slide rack metallic clack
    pushGrain({0.0, 0.055, 980.0, 1620.0, 0.22f, 0.34f, 0.02f, seed});
    pushGrain({0.0, 0.062, 1520.0, 740.0, 0.20f, 0.28f, 0.02f, seed + 17u});
  }
}

void AudioEngine::playHeadshotPing() {
  pushGrain({0.0, 0.11, 1960.0, 2340.0, 0.21f, 0.06f, 0.0f, 0x13579BDFu});
}

void AudioEngine::playCashChime() {
  pushGrain({0.0, 0.16, 880.0, 1320.0, 0.18f, 0.0f, 0.0f, 0x1111u});
  pushGrain({0.0, 0.22, 1320.0, 1760.0, 0.14f, 0.0f, 0.0f, 0x2222u});
}

void AudioEngine::playUiClick() {
  pushGrain({0.0, 0.022, 1480.0, 880.0, 0.11f, 0.10f, 0.0f, 0x3333u});
}

void AudioEngine::playSirenPulse() {
  pushGrain({0.0, 0.30, 660.0, 1120.0, 0.15f, 0.02f, 0.0f, 0x4444u});
}

void AudioEngine::playSpatialSiren(const glm::vec3& worldPos) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 155.0f, att, pan);
  if (att <= 0.01f) return;
  pushGrain({0.0, 0.32, 650.0, 1140.0, 0.17f * att, 0.02f, pan, 0x5555u});
}

void AudioEngine::playCarHorn(bool sporty) {
  const double f1 = sporty ? 466.16 : 392.0; // Bb4/D5 Italian exotic vs G4/B4 dual-tone sedan horn
  const double f2 = sporty ? 587.33 : 493.88;
  pushGrain({0.0, 0.28, f1, f1 * 0.995, 0.20f, 0.04f, -0.05f, 0x6666u});
  pushGrain({0.0, 0.28, f2, f2 * 0.995, 0.18f, 0.04f,  0.05f, 0x7777u});
}

void AudioEngine::playTurnSignalTick(bool highTick) {
  const double f = highTick ? 1580.0 : 1190.0;
  pushGrain({0.0, 0.016, f, f * 0.65, 0.11f, 0.15f, -0.10f, 0x8888u});
}

void AudioEngine::playGearShiftPop() {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 1103515245u + 12345u);
  pushGrain({0.0, 0.095, 135.0, 52.0, 0.16f, 0.64f, 0.0f, seed});
}

void AudioEngine::playPitBell(bool roundEnd) {
  pushGrain({0.0, roundEnd ? 0.65 : 0.48, roundEnd ? 980.0 : 1140.0, roundEnd ? 955.0 : 1120.0, 0.26f, 0.04f, 0.0f, 0x9999u});
}

void AudioEngine::playCrowdCheer(float intensity) {
  ActiveGrain g;
  g.duration = 0.72;
  g.freq = 320.0;
  g.endFreq = 180.0;
  g.gain = std::clamp(intensity, 0.2f, 1.0f) * 0.22f;
  g.noiseMix = 0.88f;
  g.rng = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 1597334677u + 53u);
  pushGrain(g);
}

void AudioEngine::playVehicleCrash(float strength) {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 2869860233u + 19u);
  const float s = std::clamp(strength, 0.2f, 1.3f);
  // Sheet-metal crunch + glass/trim rattle
  pushGrain({0.0, 0.26, 155.0, 34.0, s * 0.38f, 0.68f, 0.0f, seed});
  pushGrain({0.0, 0.14, 1420.0, 360.0, s * 0.20f, 0.78f, 0.0f, seed ^ 0x7F31u});
}

void AudioEngine::playExplosion(const glm::vec3& worldPos) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 185.0f, att, pan);
  if (att <= 0.01f) return;
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 40503u + 7u);
  pushGrain({0.0, 0.68, 118.0, 22.0, 0.54f * att, 0.78f, pan, seed});
  pushGrain({0.0, 0.12, 680.0, 120.0, 0.32f * att, 0.85f, pan, seed + 31u});
}

void AudioEngine::setEngineState(bool inVehicle, float speedRatio) {
  engineGain_.store(inVehicle ? 0.095f : 0.0f, std::memory_order_relaxed);
  engineSpeedRatio_.store(std::clamp(speedRatio, 0.0f, 1.5f), std::memory_order_relaxed);
  if (!inVehicle) {
    tireSlipGain_.store(0.0f, std::memory_order_relaxed);
  }
}

void AudioEngine::setVehicleAudioState(
  bool inVehicle,
  float rpmNorm01,
  float throttle01,
  float speedRatio,
  float tireSlip01,
  int archetype
) {
  if (!inVehicle) {
    engineGain_.store(0.0f, std::memory_order_relaxed);
    tireSlipGain_.store(0.0f, std::memory_order_relaxed);
    return;
  }
  const float thr = std::clamp(throttle01, 0.0f, 1.0f);
  engineGain_.store(0.068f + 0.062f * thr, std::memory_order_relaxed);
  engineRpmNorm_.store(std::clamp(rpmNorm01, 0.05f, 1.15f), std::memory_order_relaxed);
  engineThrottle_.store(thr, std::memory_order_relaxed);
  engineSpeedRatio_.store(std::clamp(speedRatio, 0.0f, 1.5f), std::memory_order_relaxed);
  engineArchetype_.store(archetype, std::memory_order_relaxed);
  const float slipGain = (tireSlip01 > 0.26f) ? std::clamp((tireSlip01 - 0.26f) * 0.16f, 0.0f, 0.13f) : 0.0f;
  tireSlipGain_.store(slipGain, std::memory_order_relaxed);
}

void AudioEngine::setWeatherAudioState(float rainIntensity01, float windIntensity01) {
  weatherRainGain_.store(std::clamp(rainIntensity01, 0.0f, 1.0f) * 0.075f, std::memory_order_relaxed);
  weatherWindGain_.store(std::clamp(windIntensity01, 0.0f, 1.0f) * 0.055f, std::memory_order_relaxed);
}

void AudioEngine::playThunderclap(float intensity) {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 1664525u + 99u);
  const float k = std::clamp(intensity, 0.3f, 1.2f);
  pushGrain({0.0, 0.22, 340.0, 90.0, 0.26f * k, 0.88f, -0.15f, seed});
  pushGrain({0.0, 1.35, 78.0, 24.0, 0.38f * k, 0.82f,  0.12f, seed + 57u});
}

void AudioEngine::setCarRadioState(bool active, int stationIdx) {
  radioActive_.store(active && stationIdx > 0, std::memory_order_relaxed);
  radioStation_.store(std::clamp(stationIdx, 0, 4), std::memory_order_relaxed);
}

void AudioEngine::playRadioTuneSweep() {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 2654435761u + 17u);
  pushGrain({0.0, 0.095, 2240.0, 740.0, 0.14f, 0.82f, 0.0f, seed});
  pushGrain({0.0, 0.038, 1280.0, 1560.0, 0.10f, 0.12f, 0.0f, seed + 23u});
}

void AudioEngine::playHeavyBagHit(const glm::vec3& worldPos, float strength) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 42.0f, att, pan);
  if (att <= 0.01f) return;
  const float s = std::clamp(strength, 0.25f, 1.35f) * att;
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 2246822519u + 41u);
  // Deep stuffed-leather thump + crisp galvanized steel chain rattle
  pushGrain({0.0, 0.14, 148.0, 44.0, 0.36f * s, 0.42f, pan, seed});
  pushGrain({0.0, 0.055, 620.0, 210.0, 0.18f * s, 0.65f, pan, seed + 7u});
  pushGrain({0.0, 0.19, 2680.0, 1890.0, 0.11f * s, 0.52f, pan, seed + 19u});
}

void AudioEngine::playPowerRepChime(bool sweetSpot) {
  if (sweetSpot) {
    pushGrain({0.0, 0.13, 1046.5, 1567.98, 0.19f, 0.02f, 0.0f, 0xA11CEu});
    pushGrain({0.0, 0.20, 1567.98, 2093.0, 0.15f, 0.02f, 0.0f, 0xB22DFu});
  } else {
    pushGrain({0.0, 0.08, 587.33, 659.25, 0.13f, 0.08f, 0.0f, 0xC33E0u});
  }
}

void AudioEngine::playParachuteDeploy() {
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 3266489917u + 61u);
  pushGrain({0.0, 0.24, 520.0, 110.0, 0.34f, 0.78f, 0.0f, seed});
  pushGrain({0.0, 0.55, 190.0, 65.0, 0.22f, 0.90f, 0.0f, seed + 37u});
}

void AudioEngine::playHydrantBurst(const glm::vec3& worldPos) {
  float att = 1.0f, pan = 0.0f;
  computeSpatial(worldPos, 85.0f, att, pan);
  if (att <= 0.01f) return;
  const uint32_t seed = static_cast<uint32_t>(writeIdx_.load(std::memory_order_relaxed) * 1597334677u + 83u);
  pushGrain({0.0, 0.11, 940.0, 320.0, 0.28f * att, 0.35f, pan, seed});
  pushGrain({0.0, 0.95, 420.0, 180.0, 0.26f * att, 0.92f, pan, seed + 29u});
}

void AudioEngine::playPhoneRingPulse() {
  pushGrain({0.0, 0.09, 1174.66, 1396.91, 0.15f, 0.0f, 0.08f, 0x7171u});
  pushGrain({0.0, 0.12, 1567.98, 1174.66, 0.13f, 0.0f, 0.08f, 0x7272u});
}

void AudioEngine::setMixVolumes(float master, float sfx, float voice, float music) {
  masterVolume_.store(std::clamp(master, 0.0f, 1.0f), std::memory_order_relaxed);
  sfxVolume_.store(std::clamp(sfx, 0.0f, 1.0f), std::memory_order_relaxed);
  voiceVolume_.store(std::clamp(voice, 0.0f, 1.0f), std::memory_order_relaxed);
  musicVolume_.store(std::clamp(music, 0.0f, 1.0f), std::memory_order_relaxed);
}

void AudioEngine::mixSamples(float* output, uint32_t frameCount) {
  if (paused_.load(std::memory_order_relaxed)) {
    std::memset(output, 0, frameCount * 2 * sizeof(float));
    return;
  }
  const float masterMul = masterVolume_.load(std::memory_order_relaxed);
  const float sfxMul = sfxVolume_.load(std::memory_order_relaxed) * masterMul;
  const float voiceMul = voiceVolume_.load(std::memory_order_relaxed) * masterMul;
  const float musicMul = musicVolume_.load(std::memory_order_relaxed) * masterMul;

  const double dt = 1.0 / std::max(8000.0, sampleRate_);
  const float engGain = engineGain_.load(std::memory_order_relaxed) * sfxMul;
  const float rpmNorm = engineRpmNorm_.load(std::memory_order_relaxed);
  const float engThr = engineThrottle_.load(std::memory_order_relaxed);
  const float skidGain = tireSlipGain_.load(std::memory_order_relaxed) * sfxMul;
  const int arch = engineArchetype_.load(std::memory_order_relaxed);
  const float rainGain = weatherRainGain_.load(std::memory_order_relaxed) * sfxMul;
  const float windGain = weatherWindGain_.load(std::memory_order_relaxed) * sfxMul;

  double baseHz = 36.0 + static_cast<double>(rpmNorm) * 96.0;
  double harmRatioB = 2.0;
  double harmRatioC = 3.0;
  if (arch == 1) { // V8 Muscle / Heavy uneven cross-plane burble
    baseHz = 28.0 + static_cast<double>(rpmNorm) * 84.0;
    harmRatioB = 1.5;
    harmRatioC = 2.5;
  } else if (arch == 2) { // V10 Exotic high-rev scream
    baseHz = 46.0 + static_cast<double>(rpmNorm) * 168.0;
    harmRatioB = 2.5;
    harmRatioC = 5.0;
  } else if (arch == 4) { // Helicopter rotor blade slap + turbine whine
    baseHz = 13.5 + static_cast<double>(rpmNorm) * 5.5;
    harmRatioB = 2.0;
    harmRatioC = 26.0;
  } else if (arch == 5) { // Fixed-wing Prop / Twin-Turbofan Jet whine + thrust roar
    baseHz = 92.0 + static_cast<double>(rpmNorm) * 245.0;
    harmRatioB = 2.02;
    harmRatioC = 5.4;
  }

  const bool radioOn = radioActive_.load(std::memory_order_relaxed);
  const int radioSt = radioStation_.load(std::memory_order_relaxed);

  std::shared_ptr<const DecodedClip> voiceRef, commsRef, musicRef;
  size_t vCur = 0, cCur = 0, mCur = 0;
  float vGain = 0.0f, cGain = 0.0f, cPan = 0.0f, mGain = 0.0f;
  bool mLoop = true;
  const bool haveStreamLock = streamMutex_.try_lock();
  if (haveStreamLock) {
    voiceRef = activeVoice_; vCur = voiceFrameCursor_; vGain = voiceGain_;
    commsRef = activeComms_; cCur = commsFrameCursor_; cGain = commsGain_; cPan = commsPan_;
    musicRef = activeMusic_; mCur = musicFrameCursor_; mGain = musicGain_; mLoop = musicLoop_;
  }

  constexpr double kTwoPi = 6.283185307179586;
  // One-pole slew rates for engine pitch/load and exhaust filtering (sample-rate derived).
  const float kEngPitchK = static_cast<float>(1.0 - std::exp(-dt * 12.0));
  const float kEngThrK   = static_cast<float>(1.0 - std::exp(-dt * 7.0));
  const bool engAircraft = (arch == 4 || arch == 5);

  for (uint32_t i = 0; i < frameCount; ++i) {
    float left = 0.0f;
    float right = 0.0f;

    bool voiceActiveThisFrame = false;
    if (voiceRef && vCur < voiceRef->frameCount()) {
      left += voiceRef->stereoSamples[vCur * 2 + 0] * vGain * voiceMul;
      right += voiceRef->stereoSamples[vCur * 2 + 1] * vGain * voiceMul;
      ++vCur;
      voiceActiveThisFrame = true;
    }
    if (commsRef && cCur < commsRef->frameCount()) {
      const float mono = 0.5f * (commsRef->stereoSamples[cCur * 2 + 0] + commsRef->stereoSamples[cCur * 2 + 1]) * cGain * voiceMul;
      const float ang = (std::clamp(cPan, -1.0f, 1.0f) + 1.0f) * 0.78539816f;
      left += mono * std::cos(ang);
      right += mono * std::sin(ang);
      ++cCur;
      voiceActiveThisFrame = true;
    }
    if (musicRef && musicRef->frameCount() > 0) {
      if (mCur >= musicRef->frameCount() && mLoop) mCur = 0;
      if (mCur < musicRef->frameCount()) {
        const float duck = voiceActiveThisFrame ? 0.42f : 1.0f;
        left += musicRef->stereoSamples[mCur * 2 + 0] * mGain * duck * musicMul;
        right += musicRef->stereoSamples[mCur * 2 + 1] * mGain * duck * musicMul;
        ++mCur;
      }
    }

    // Procedural In-Car Stereo Radio Synthesizer (ducks smoothly during voiceovers/news)
    if (radioOn && radioSt >= 1 && radioSt <= 4 && musicMul > 0.001f) {
      const double bpm = (radioSt == 1) ? 110.0 : (radioSt == 2) ? 94.0 : (radioSt == 3) ? 128.0 : 82.0;
      radioBeatClock_ += dt * (bpm / 60.0);
      if (radioBeatClock_ >= 16.0) radioBeatClock_ -= 16.0;
      const int barIdx = static_cast<int>(radioBeatClock_ / 4.0) & 3;
      const double beatFrac = radioBeatClock_ - std::floor(radioBeatClock_);
      const int step16 = static_cast<int>(radioBeatClock_ * 4.0) & 15;
      const double step16Frac = (radioBeatClock_ * 4.0) - std::floor(radioBeatClock_ * 4.0);

      static constexpr double kRootsSynth[4] = {55.0, 43.65, 65.41, 49.0}; // Am - F - C - G
      static constexpr double kRootsFunk[4]  = {49.0, 58.27, 65.41, 55.0}; // Gm - Bb - C - Am
      static constexpr double kRootsTech[4]  = {41.20, 41.20, 49.0, 46.25}; // E1 warehouse
      const double rootHz = (radioSt == 1) ? kRootsSynth[barIdx]
                          : (radioSt == 2) ? kRootsFunk[barIdx]
                          : (radioSt == 3) ? kRootsTech[barIdx]
                                           : 65.41;

      const double octMul = (radioSt == 1 && (step16 & 1)) ? 2.0 : 1.0;
      radioBassPhase_ += dt * rootHz * octMul;
      if (radioBassPhase_ > 1.0) radioBassPhase_ -= std::floor(radioBassPhase_);

      static constexpr double kArpSemis[8] = {1.0, 1.1892, 1.4983, 2.0, 1.4983, 1.3348, 1.1892, 1.4983};
      const double leadHz = rootHz * 4.0 * kArpSemis[step16 & 7];
      radioLeadPhase_ += dt * leadHz;
      if (radioLeadPhase_ > 1.0) radioLeadPhase_ -= std::floor(radioLeadPhase_);
      radioPadPhase_ += dt * (rootHz * 2.003);
      if (radioPadPhase_ > 1.0) radioPadPhase_ -= std::floor(radioPadPhase_);

      float rL = 0.0f, rR = 0.0f;
      if (radioSt == 4) {
        // CRUISER TALK 98.4: Warm late-night FM electric piano lounge chord bed
        const float pad = static_cast<float>(std::sin(kTwoPi * radioPadPhase_) * 0.55 + std::sin(kTwoPi * radioLeadPhase_ * 0.5) * 0.35);
        rL = pad * 0.045f;
        rR = pad * 0.048f;
      } else {
        // Punchy four-on-the-floor / G-funk kick drum + bassline + stereo lead arp
        const float kickEnv = static_cast<float>(std::exp(-beatFrac * 11.0));
        const float kick = static_cast<float>(std::sin(kTwoPi * (54.0 + 95.0 * kickEnv) * beatFrac)) * kickEnv * 0.14f;
        const float bassEnv = static_cast<float>(std::exp(-step16Frac * (radioSt == 3 ? 5.5 : 3.4)));
        const float bassSaw = static_cast<float>(2.0 * radioBassPhase_ - 1.0);
        const float bass = std::tanh(bassSaw * 1.8f) * bassEnv * 0.095f;
        const float leadEnv = static_cast<float>(std::exp(-step16Frac * 4.2));
        const float lead = static_cast<float>(std::sin(kTwoPi * radioLeadPhase_)) * leadEnv * (radioSt == 2 ? 0.065f : 0.052f);
        const float pad = static_cast<float>(std::sin(kTwoPi * radioPadPhase_)) * 0.038f;
        rL = kick + bass + lead * 0.85f + pad * 1.12f;
        rR = kick + bass + lead * 1.15f + pad * 0.88f;
      }
      const float rDuck = voiceActiveThisFrame ? 0.25f : 1.0f;
      left  += rL * musicMul * rDuck;
      right += rR * musicMul * rDuck;
    }

    // Vehicle / helicopter engine: filtered firing-order pulse train.
    // The old voicing was three bare sines plus a hard saw, which read as a buzzing synth tone.
    // Now each power stroke is a pressure pulse through a load-dependent exhaust lowpass, with an
    // intake rush bed and cabin rumble underneath, and the pitch slews so shifts glide.
    if (engGain > 0.0008f) {
      engineBaseHzSmooth_ += (static_cast<float>(baseHz) - engineBaseHzSmooth_) * kEngPitchK;
      engineThrSmooth_ += (engThr - engineThrSmooth_) * kEngThrK;
      const float hz = std::max(6.0f, engineBaseHzSmooth_);
      const float thrS = std::clamp(engineThrSmooth_, 0.0f, 1.0f);
      const float load = 0.45f + 0.55f * thrS;

      enginePhaseA_ += dt * hz;
      if (enginePhaseA_ > 1.0) enginePhaseA_ -= std::floor(enginePhaseA_);
      const double cyl = enginePhaseA_ * 4.0;
      const double frac = cyl - std::floor(cyl);
      float pulse = static_cast<float>(std::exp(-frac * 7.0));
      float pulseSlow = static_cast<float>(std::exp(-frac * 2.1));
      if (engAircraft) { pulse = 1.0f; pulseSlow = 1.0f; }

      const float toneA = static_cast<float>(std::sin(kTwoPi * enginePhaseA_));
      const float toneB = static_cast<float>(std::sin(kTwoPi * enginePhaseA_ * harmRatioB));
      const float toneC = static_cast<float>(std::sin(kTwoPi * enginePhaseA_ * harmRatioC));

      ambientRng_ = ambientRng_ * 1664525u + 1013904223u;
      const float nse = (static_cast<float>((ambientRng_ >> 9) & 0x7FFF) / 16384.0f) - 1.0f;
      engineNoiseLp_ += (nse - engineNoiseLp_) * (0.030f + 0.170f * load);

      const float raw = toneA * 0.40f * pulseSlow
                      + toneB * 0.22f * pulse
                      + toneC * (0.05f + 0.10f * load) * pulseSlow
                      + engineNoiseLp_ * (0.30f + 0.55f * load) * pulseSlow;

      const float cut = std::clamp(0.055f + 0.30f * load + 0.16f * std::min(1.0f, hz / 120.0f), 0.02f, 0.85f);
      engineLpA_ += (raw - engineLpA_) * cut;
      engineLpB_ += (engineLpA_ - engineLpB_) * cut;
      engineRumbleLp_ += (engineLpB_ - engineRumbleLp_) * 0.008f;

      const float voiced = std::tanh((engineLpB_ + engineRumbleLp_ * 2.4f) * (1.35f + 1.1f * load)) * engGain;
      left += voiced;
      right += voiced * (0.985f + 0.015f * load);
    }

    // Continuous Pacejka Tire-Slip Drift Squeal
    if (skidGain > 0.0008f) {
      ambientRng_ = ambientRng_ * 1664525u + 1013904223u;
      const float nse = (static_cast<float>((ambientRng_ >> 9) & 0x7FFF) / 16384.0f) - 1.0f;
      skidPhaseA_ += dt * 1160.0;
      skidPhaseB_ += dt * 1490.0;
      if (skidPhaseA_ > 1.0) skidPhaseA_ -= 1.0;
      if (skidPhaseB_ > 1.0) skidPhaseB_ -= 1.0;
      const float squeal = (static_cast<float>(std::sin(kTwoPi * skidPhaseA_)) * 0.55f +
                            static_cast<float>(std::sin(kTwoPi * skidPhaseB_)) * 0.35f) *
                           (0.65f + 0.35f * nse) * skidGain;
      left += squeal;
      right += squeal;
    }

    // Ambient Rain Patter & Storm / Snow Wind Bed
    if (rainGain > 0.0005f || windGain > 0.0005f) {
      ambientRng_ = ambientRng_ * 1664525u + 1013904223u;
      const float wL = (static_cast<float>((ambientRng_ >> 8) & 0xFFFF) / 32768.0f) - 1.0f;
      ambientRng_ = ambientRng_ * 1664525u + 1013904223u;
      const float wR = (static_cast<float>((ambientRng_ >> 8) & 0xFFFF) / 32768.0f) - 1.0f;

      if (rainGain > 0.0005f) {
        rainFilterLpL_ += (wL - rainFilterLpL_) * 0.24f;
        rainFilterLpR_ += (wR - rainFilterLpR_) * 0.24f;
        // Crisp Stereo Raindrop Patter (bandpass = raw - lowpass)
        left  += (rainFilterLpL_ * 0.65f + (wL - rainFilterLpL_) * 0.35f) * rainGain;
        right += (rainFilterLpR_ * 0.65f + (wR - rainFilterLpR_) * 0.35f) * rainGain;
      }
      if (windGain > 0.0005f) {
        windFilterLp_ += (0.5f * (wL + wR) - windFilterLp_) * 0.018f;
        left  += windFilterLp_ * windGain * 1.6f;
        right += windFilterLp_ * windGain * 1.6f;
      }
    }

    for (auto& g : grains_) {
      if (g.phase >= g.duration) continue;
      if (g.phase < 0.0) {
        g.phase += dt;
        continue;
      }
      const double u = g.phase / g.duration;
      const double env = g.isVoice
        ? (std::sin(3.14159265358979323846 * u) * (1.0 - 0.25 * u))
        : (0.5 * (1.0 - std::cos(kTwoPi * u)) * std::exp(-u * 3.2));
      const double freq = g.freq + (g.endFreq - g.freq) * u;
      double tone = std::sin(kTwoPi * freq * g.phase);
      if (g.isVoice) {
        // Rich human vocal-cord glottal harmonics + F1 vowel formant resonance
        const double h2 = 0.54 * std::sin(kTwoPi * (freq * 2.0) * g.phase);
        const double h3 = 0.30 * std::sin(kTwoPi * (freq * 3.0) * g.phase);
        const double f1 = 0.36 * std::sin(kTwoPi * g.formantFreq * g.phase) *
                          (0.5 + 0.5 * std::cos(kTwoPi * freq * g.phase));
        tone = std::tanh((tone + h2 + h3 + f1) * 0.82);
      }

      g.rng = g.rng * 1664525u + 1013904223u;
      const float white = (static_cast<float>((g.rng >> 8) & 0xFFFF) / 32768.0f) - 1.0f;
      const float mixed = static_cast<float>(tone) * (1.0f - g.noiseMix) + white * g.noiseMix;
      const float busMul = g.isVoice ? voiceMul : sfxMul;
      const float val = mixed * static_cast<float>(env) * g.gain * busMul;

      const float p = std::clamp(g.pan, -1.0f, 1.0f);
      const float ang = (p + 1.0f) * 0.78539816f;
      left += val * std::cos(ang);
      right += val * std::sin(ang);
      g.phase += dt;
    }
    output[i * 2 + 0] = std::tanh(left);
    output[i * 2 + 1] = std::tanh(right);
  }

  if (haveStreamLock) {
    voiceFrameCursor_ = vCur;
    if (activeVoice_ && voiceFrameCursor_ >= activeVoice_->frameCount()) activeVoice_.reset();
    commsFrameCursor_ = cCur;
    if (activeComms_ && commsFrameCursor_ >= activeComms_->frameCount()) activeComms_.reset();
    musicFrameCursor_ = mCur;
    if (activeMusic_ && !musicLoop_ && musicFrameCursor_ >= activeMusic_->frameCount()) activeMusic_.reset();
    streamMutex_.unlock();
  }
}

} // namespace westgate
