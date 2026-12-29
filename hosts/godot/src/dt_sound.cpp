#include "dt_sound.h"

#include <algorithm>

#include <godot_cpp/classes/audio_server.hpp>

using namespace godot;

Ref<AudioStreamPlayback> DtSound::_instantiate_playback() const {
  Ref<DtSoundPlayback> playback;
  playback.instantiate();
  playback->set_source(source_, static_cast<int>(AudioServer::get_singleton()->get_mix_rate()));
  return playback;
}

int32_t DtSoundPlayback::_mix(AudioFrame *buffer, float, int32_t frames) {
  static_assert(sizeof(AudioFrame) == 2 * sizeof(float));
  if (source_) {
    // Only opening and closing the simulation holds the lock, and the audio thread must not wait for either.
    const std::unique_lock lock(source_->mutex, std::try_to_lock);
    if (lock && source_->sim) {
      dt_render_audio(source_->sim, &buffer->left, frames, rate_);
      return frames;
    }
  }
  std::fill_n(buffer, frames, AudioFrame{0, 0});
  return frames;
}
