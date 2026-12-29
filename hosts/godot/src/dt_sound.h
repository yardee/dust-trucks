#pragma once

#include <memory>
#include <mutex>

#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>

#include "dt/dt_api.h"

// The simulation as the audio thread sees it. The core must not be destroyed while it renders sound.
struct SoundSource {
  std::mutex mutex;
  dt_sim *sim = nullptr;
};

// Plays the sound made by the core of one DtHost.
class DtSound : public godot::AudioStream {
  GDCLASS(DtSound, godot::AudioStream)

 public:
  void set_source(std::shared_ptr<SoundSource> source) { source_ = std::move(source); }

  godot::Ref<godot::AudioStreamPlayback> _instantiate_playback() const override;
  godot::String _get_stream_name() const override { return "Dust Trucks"; }
  double _get_length() const override { return 0; }
  bool _is_monophonic() const override { return true; }

 protected:
  static void _bind_methods() {}

 private:
  std::shared_ptr<SoundSource> source_;
};

class DtSoundPlayback : public godot::AudioStreamPlayback {
  GDCLASS(DtSoundPlayback, godot::AudioStreamPlayback)

 public:
  void set_source(std::shared_ptr<SoundSource> source, int rate) {
    source_ = std::move(source);
    rate_ = rate;
  }

  void _start(double from) override { playing_ = true; }
  void _stop() override { playing_ = false; }
  bool _is_playing() const override { return playing_; }
  int32_t _get_loop_count() const override { return 0; }
  double _get_playback_position() const override { return 0; }
  int32_t _mix(godot::AudioFrame *buffer, float rate_scale, int32_t frames) override;

 protected:
  static void _bind_methods() {}

 private:
  std::shared_ptr<SoundSource> source_;
  int rate_ = 48000;
  bool playing_ = false;
};
