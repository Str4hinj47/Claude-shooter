#pragma once
#include <atomic>
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace westgate {

enum class NpcVoiceTone : uint8_t {
  CalmChat        = 0,
  FriendlyGreet   = 1,
  SarcasticQuip   = 2,
  AnnoyedSnap     = 3,
  AggressiveShout = 4,
  TerrifiedScream = 5,
  PainGrunt       = 6,
  ImpressedHype   = 7,
};

class AudioEngine {
public:
  AudioEngine() = default;
  virtual ~AudioEngine();

  AudioEngine(const AudioEngine&) = delete;
  AudioEngine& operator=(const AudioEngine&) = delete;

  bool init();
  void shutdown();

  // Configure root directory containing audio/{chapters,missions,story,bosses,comms,surveillance} MP3 clips.
  void setAssetsRoot(const std::string& publicRoot);

  /** Decode an MP3/WAV file via miniaudio's built-in decoder into interleaved stereo float32 PCM. */
  static bool decodeAudioFileToStereo(const std::string& fullPath, uint32_t targetSampleRate, std::vector<float>& outStereoFrames);

  /** Play recorded story/briefing/dispatch/surveillance MP3 voiceover (ducks background music automatically). */
  virtual bool playVoiceClip(const std::string& relPath, float gain = 0.86f);

  /** Play 3D spatialized enemy squad / police comms MP3 callout (`comms_*.mp3`). */
  virtual bool playSpatialComms(const std::string& relPath, const glm::vec3& worldPos, float gain = 0.80f);

  /** Play 3D spatialized multi-syllable formant vocalization for reactive city NPCs (honors Voice volume). */
  virtual void playSpatialNpcVoice(
    const glm::vec3& worldPos,
    float pitchScale,
    NpcVoiceTone tone,
    uint32_t phraseSeed
  );

  /** Play or stop chapter/mission soundtrack MP3 (`audio/missions/ch00.mp3` .. `ch09.mp3`). */
  virtual bool playMusicTrack(const std::string& relPath, float gain = 0.24f, bool loop = true);
  virtual void stopMusicTrack();
  bool isVoicePlaying() const;

  /** Update 3D listener transform (player/camera world position + yaw in radians). */
  virtual void setListener(const glm::vec3& pos, float yawRad);

  /** Triggered by PlayerController footstep cadence (dry pavement, wet splash, or snow crunch). */
  virtual void playFootstep(float intensity = 0.7f, bool inWater = false, bool onSnow = false);

  /** Triggered by melee hits in the Iron Pit or world combat. */
  virtual void playImpact(float strength = 0.8f);
  virtual void playSpatialImpact(const glm::vec3& worldPos, float strength = 0.8f);

  /** Triggered by firearms (per-caliber punch + mechanical tail or suppressed subsonic thwip). */
  virtual void playGunshot(bool suppressed, float pitch = 1.0f);
  virtual void playWeaponFire(const std::string& weaponId, bool suppressed);
  virtual void playSpatialGunshot(const glm::vec3& worldPos, bool suppressed, float pitch = 1.0f);
  virtual void playReloadStage(int stage); // 0 = mag release, 1 = mag lock, 2 = bolt/slide rack
  virtual void playHeadshotPing();

  /** Triggered by contract/race/shop payouts & UI actions. */
  virtual void playCashChime();
  virtual void playUiClick();

  /** Triggered by nearby pursuing police cruiser siren or civilian dual-tone car horn. */
  virtual void playSirenPulse();
  virtual void playSpatialSiren(const glm::vec3& worldPos);
  virtual void playCarHorn(bool sporty = false);
  virtual void playTurnSignalTick(bool highTick = true);
  virtual void playGearShiftPop();

  /** Iron Pit bell ring & crowd roar. */
  virtual void playPitBell(bool roundEnd = false);
  virtual void playCrowdCheer(float intensity = 0.85f);

  /** Vehicle impact, explosions & continuous multi-harmonic engine/tire/rotor synthesis. */
  virtual void playVehicleCrash(float strength = 0.8f);
  virtual void playExplosion(const glm::vec3& worldPos);
  virtual void setEngineState(bool inVehicle, float speedRatio);
  // archetype: 0 = I4 Sedan, 1 = V8 Muscle/Truck, 2 = V10 Exotic, 3 = Marine Boat, 4 = Helicopter Rotor
  virtual void setVehicleAudioState(
    bool inVehicle,
    float rpmNorm01,
    float throttle01,
    float speedRatio,
    float tireSlip01,
    int archetype
  );

  /** Continuous Rain Patter, Winter/Storm Wind Rush & Rolling Thunderclap. */
  virtual void setWeatherAudioState(float rainIntensity01, float windIntensity01);
  virtual void playThunderclap(float intensity = 0.9f);

  /** Car Radio Synthesizer (0=Off, 1=Westgate FM, 2=Bayshore 96.1, 3=Pulse 104.5, 4=Cruiser Talk 98.4). */
  virtual void setCarRadioState(bool active, int stationIdx);
  virtual void playRadioTuneSweep();

  /** Gym heavy-bag leather thud + chain rattle, workout Power Rep chime, Parachute snap, Hydrant burst & Phone ring. */
  virtual void playHeavyBagHit(const glm::vec3& worldPos, float strength = 0.85f);
  virtual void playPowerRepChime(bool sweetSpot);
  virtual void playParachuteDeploy();
  virtual void playHydrantBurst(const glm::vec3& worldPos);
  virtual void playPhoneRingPulse();

  /** Real-time AAA audio bus mixer & simulation pause mute. */
  void setMixVolumes(float master, float sfx, float voice, float music);
  void setPaused(bool paused) { paused_.store(paused, std::memory_order_relaxed); }
  bool isPaused() const { return paused_.load(std::memory_order_relaxed); }

  bool initialized() const { return initialized_; }

private:
  struct ActiveGrain {
    double phase = 0.0;
    double duration = 0.1;
    double freq = 140.0;
    double endFreq = 60.0;
    float gain = 0.25f;
    float noiseMix = 0.35f;
    float pan = 0.0f; // -1 = left, 0 = center, +1 = right
    uint32_t rng = 0x1234567u;
    double formantFreq = 0.0;
    bool isVoice = false;
  };

  void computeSpatial(const glm::vec3& worldPos, float maxDist, float& outGain, float& outPan) const;
  void pushGrain(const ActiveGrain& g);
  void mixSamples(float* output, uint32_t frameCount);
  static void dataCallback(void* device, void* output, const void* input, uint32_t frameCount);

  struct Impl;
  Impl* impl_ = nullptr;
  bool initialized_ = false;
  std::atomic<uint32_t> writeIdx_{0};
  std::atomic<float> listenerX_{0.0f};
  std::atomic<float> listenerY_{0.0f};
  std::atomic<float> listenerZ_{0.0f};
  std::atomic<float> listenerYaw_{0.0f};

  std::atomic<float> engineGain_{0.0f};
  std::atomic<float> engineSpeedRatio_{0.0f};
  std::atomic<float> engineRpmNorm_{0.15f};
  std::atomic<float> engineThrottle_{0.0f};
  std::atomic<float> tireSlipGain_{0.0f};
  std::atomic<int> engineArchetype_{0};

  std::atomic<float> weatherRainGain_{0.0f};
  std::atomic<float> weatherWindGain_{0.0f};

  std::atomic<float> masterVolume_{0.90f};
  std::atomic<float> sfxVolume_{0.90f};
  std::atomic<float> voiceVolume_{1.00f};
  std::atomic<float> musicVolume_{0.70f};
  std::atomic<bool> paused_{false};

  double enginePhaseA_ = 0.0;
  double enginePhaseB_ = 0.0;
  double enginePhaseC_ = 0.0;
  // Engine voicing state: pitch/load are slewed sample-accurately so gear changes glide instead of
  // stepping, and the exhaust is a filtered firing-pulse train rather than a bare sine stack.
  float engineBaseHzSmooth_ = 0.0f;
  float engineThrSmooth_ = 0.0f;
  float engineLpA_ = 0.0f;
  float engineLpB_ = 0.0f;
  float engineNoiseLp_ = 0.0f;
  float engineRumbleLp_ = 0.0f;
  double skidPhaseA_ = 0.0;
  double skidPhaseB_ = 0.0;
  uint32_t ambientRng_ = 0x9E3779B9u;
  float rainFilterLpL_ = 0.0f;
  float rainFilterLpR_ = 0.0f;
  float windFilterLp_ = 0.0f;

  std::vector<ActiveGrain> grains_;
  double sampleRate_ = 48000.0;

  struct DecodedClip {
    std::vector<float> stereoSamples; // interleaved L, R
    size_t frameCount() const { return stereoSamples.size() / 2; }
  };
  std::shared_ptr<const DecodedClip> loadOrGetClip(const std::string& relPath);

  std::string assetsRoot_;
  mutable std::mutex streamMutex_;
  std::unordered_map<std::string, std::shared_ptr<const DecodedClip>> clipCache_;

  std::shared_ptr<const DecodedClip> activeVoice_;
  size_t voiceFrameCursor_ = 0;
  float voiceGain_ = 0.85f;
  float voicePan_ = 0.0f;

  std::shared_ptr<const DecodedClip> activeComms_;
  size_t commsFrameCursor_ = 0;
  float commsGain_ = 0.75f;
  float commsPan_ = 0.0f;

  std::shared_ptr<const DecodedClip> activeMusic_;
  size_t musicFrameCursor_ = 0;
  float musicGain_ = 0.24f;
  bool musicLoop_ = true;
  std::string activeMusicPath_;

  std::atomic<bool> radioActive_{false};
  std::atomic<int> radioStation_{0};
  double radioBeatClock_ = 0.0;
  double radioBassPhase_ = 0.0;
  double radioLeadPhase_ = 0.0;
  double radioPadPhase_ = 0.0;
};

} // namespace westgate
