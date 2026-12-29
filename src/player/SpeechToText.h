#pragma once

// Voice captions' speech recognizer (core/Captions.h): Whisper tiny (English), run on this
// device with whisper.cpp. The model (about 30 MB) is built into the Player, so nothing has
// to be downloaded and no sound leaves the device. Phones too; not the web Player.
namespace SpeechToText {

// Plugs the recognizer into Captions, if this Player has it and the processor can run it.
// Cheap: the model is only loaded the first time someone talks.
void install();

} // namespace SpeechToText
