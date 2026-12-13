/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.
===========================================================================
*/

// SNDDMA on MakeASound (https://github.com/eyalamirmusic/MakeASound, MIT):
// the device layer under Quake 3's software mixer (snd_dma.c / snd_mix.c),
// replacing sdl/sdl_snd.c.
//
// The model is sdl_snd.c's. The mixer paints ahead into a ring (dma.buffer,
// stereo float32 at the device's rate) and reads back the device's position
// through SNDDMA_GetDMAPos; the device callback copies out of the ring and
// advances that position. The ring is the queue between the two threads: the
// mixer only paints ahead of the read position, as it did into the DMA buffer
// of a 1999 sound card, so there is no lock (sdl_snd.c's BeginPainting/Submit
// lock the device; here they are no-ops).
//
// From dhewm3's snd_makeasound.cpp:
// - stall detection: when the device has pulled nothing for STALL_MS
//   (unplugged, being re-opened, never started), GetDMAPos moves the read
//   position by the wall clock, so s_soundtime does not freeze and sounds
//   started meanwhile still end;
// - device-change recovery through DeviceManager::setAutoRecover, with the
//   notifications printed on the game thread;
// - a rate the device comes back at that is not dma.speed is resampled in the
//   callback rather than played at the wrong pitch.
//
// VoIP capture is a second, input-only stream, opened by StartCapture and
// closed by StopCapture (no microphone held open while nobody talks), feeding a
// lock-free SPSC queue of mono 16-bit samples at 48 kHz - what cl_main.c's
// Opus encoder expects.
//
// No engine header is included; see snd_makeasound.h.

#include "snd_makeasound.h"

#include <MakeASound/Devices/DeviceManager.h>
#include <MakeASound/Realtime/SPSCQueue.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <string>

namespace
{

// The device counts as stalled when its callback has not pulled anything for
// this long; the mixer is then paced by the wall clock.
constexpr double STALL_MS = 250.0;

// How often GetDMAPos (every client frame) drains the device notifications.
constexpr double NOTIFY_POLL_MS = 100.0;

constexpr int MIN_RATE = 8000;
constexpr int MAX_RATE = 192000;
constexpr int FALLBACK_RATE = 48000;

// The block MakeASound is asked for when s_masDevSamps is 0.
constexpr int DEFAULT_BLOCK = 512;

// The mixer's ring is stereo; a device with more channels gets silence on the
// rest, a mono one the average.
constexpr int RING_CHANNELS = 2;

// VoIP: what cl_main.c captures and encodes (mono 16-bit at 48 kHz), and two
// seconds of it as the queue between the capture callback and the game.
constexpr int CAPTURE_RATE = 48000;
constexpr std::size_t CAPTURE_QUEUE_SAMPLES = CAPTURE_RATE * 2;

double NowMs()
{
	using namespace std::chrono;
	return duration<double, std::milli>( steady_clock::now().time_since_epoch() ).count();
}

const char *NotificationText( MakeASound::DeviceNotification n )
{
	using MakeASound::DeviceNotification;
	switch ( n ) {
		case DeviceNotification::Started:						return "the device (re)started";
		case DeviceNotification::Stopped:						return "the device was stopped by the system, re-opening it";
		case DeviceNotification::Rerouted:						return "the output was rerouted";
		case DeviceNotification::InterruptionBegan:				return "an interruption began";
		case DeviceNotification::InterruptionEnded:				return "the interruption ended";
		case DeviceNotification::Unlocked:						return "the audio session was unlocked";
		case DeviceNotification::InterruptionEndedShouldResume:	return "the interruption ended, resuming";
	}
	return "unknown device notification";
}

// sdl_snd.c's default device buffer for a rate (its `desired.samples`); the
// ring is ten of them, as there.
int SdlDefaultDeviceSamples( int rate )
{
	if ( rate <= 11025 ) {
		return 256;
	}
	if ( rate <= 22050 ) {
		return 512;
	}
	if ( rate <= 44100 ) {
		return 1024;
	}
	return 2048;
}

int PickRate( const MakeASound::DeviceInfo &dev )
{
	int rate = dev.currentSampleRate > 0 ? dev.currentSampleRate : dev.preferredSampleRate;
	if ( rate <= 0 ) {
		rate = FALLBACK_RATE;
	}
	return std::clamp( rate, MIN_RATE, MAX_RATE );
}

/*
===============================================================================

	Output

===============================================================================
*/

struct Output
{
	std::unique_ptr<MakeASound::DeviceManager>	devices;

	// set before the stream starts and constant while it runs
	float					*ring = nullptr;	// dma.buffer, interleaved stereo
	int						ringFrames = 0;		// dma.fullsamples
	int						rate = 0;			// dma.speed

	// shared with the callback
	std::atomic<int>		readFrame { 0 };	// dmapos / RING_CHANNELS
	std::atomic<long long>	consumed { 0 };		// device frames pulled, ever
	std::atomic<float>		gain { 1.0f };		// SNDDMA_MasterGain

	// callback only
	double					resamplePhase = 0.0;

	// game thread only
	bool					inited = false;
	long long				lastConsumed = 0;
	double					lastProgressMs = 0.0;
	double					lastPaceMs = 0.0;
	double					paceRemainder = 0.0;
	double					lastNotifyPollMs = 0.0;
	bool					stalled = false;
	std::string				deviceName;
	std::string				backendName;
};

Output playback;

/*
===================
RenderOutput

The audio thread: copy from the ring at the read position and move it on.
===================
*/
void RenderOutput( MakeASound::AudioCallbackInfo &info )
{
	auto output = info.getOutput();
	const int channels = output.getNumChannels();
	const int n = output.getNumSamples();

	if ( channels <= 0 || n <= 0 ) {
		return;
	}

	float *left = output.getChannelPointer( 0 );
	float *right = channels > 1 ? output.getChannelPointer( 1 ) : nullptr;
	for ( int c = 2; c < channels; c++ ) {
		std::memset( output.getChannelPointer( c ), 0, sizeof( float ) * (std::size_t)n );
	}

	const float *ring = playback.ring;
	const int frames = playback.ringFrames;
	const float gain = playback.gain.load( std::memory_order_relaxed );
	const int deviceRate = info.sampleRate > 0 ? info.sampleRate : playback.rate;

	int pos = playback.readFrame.load( std::memory_order_acquire );
	if ( pos < 0 || pos >= frames ) {
		pos = 0;
	}
	int next = pos;

	if ( deviceRate == playback.rate ) {
		for ( int i = 0; i < n; i++ ) {
			const float *f = ring + next * RING_CHANNELS;
			const float l = f[0] * gain;
			const float r = f[1] * gain;
			if ( right ) {
				left[i] = l;
				right[i] = r;
			} else {
				left[i] = 0.5f * ( l + r );
			}
			if ( ++next == frames ) {
				next = 0;
			}
		}
	} else {
		// the device came back at another rate: linear resampling from the
		// mixer's rate, so the pitch stays right until the next snd_restart
		const double step = (double)playback.rate / (double)deviceRate;
		double phase = playback.resamplePhase;
		for ( int i = 0; i < n; i++ ) {
			const float *a = ring + next * RING_CHANNELS;
			const float *b = ring + ( next + 1 == frames ? 0 : next + 1 ) * RING_CHANNELS;
			const float t = (float)phase;
			const float l = ( a[0] + ( b[0] - a[0] ) * t ) * gain;
			const float r = ( a[1] + ( b[1] - a[1] ) * t ) * gain;
			if ( right ) {
				left[i] = l;
				right[i] = r;
			} else {
				left[i] = 0.5f * ( l + r );
			}
			phase += step;
			while ( phase >= 1.0 ) {
				phase -= 1.0;
				if ( ++next == frames ) {
					next = 0;
				}
			}
		}
		playback.resamplePhase = phase;
	}

	// If the game thread moved the position meanwhile (it paces it while the
	// device is stalled), its value stands.
	playback.readFrame.compare_exchange_strong( pos, next, std::memory_order_acq_rel );
	playback.consumed.fetch_add( n, std::memory_order_release );
}

void PollNotifications( double now )
{
	if ( !playback.devices || now - playback.lastNotifyPollMs < NOTIFY_POLL_MS ) {
		return;
	}
	playback.lastNotifyPollMs = now;
	try {
		for ( auto note : playback.devices->drainNotifications() ) {
			Com_Printf( "MakeASound: %s\n", NotificationText( note ) );
		}
	} catch ( ... ) {
	}
}

/*
===============================================================================

	Capture (VoIP)

===============================================================================
*/

#ifdef USE_VOIP
struct Capture
{
	std::unique_ptr<MakeASound::DeviceManager>	devices;

	MakeASound::SPSCQueue<std::int16_t, CAPTURE_QUEUE_SAMPLES>	queue;
	std::atomic<long long>	pushed { 0 };		// written by the callback only
	std::atomic<int>		dropped { 0 };

	// callback only: resampling to CAPTURE_RATE
	double					phase = 0.0;
	float					previous = 0.0f;

	// game thread only
	bool					enabled = false;	// s_masCapture, and not Mumble
	bool					open = false;
	bool					reportedFailure = false;
	long long				popped = 0;
};

Capture capture;

/*
===================
RenderCapture

The capture stream's audio thread: the first input channel, resampled to
48 kHz, as 16-bit samples into the queue.
===================
*/
void RenderCapture( MakeASound::AudioCallbackInfo &info )
{
	auto input = info.getInput();
	const int n = input.getNumSamples();

	if ( input.getNumChannels() <= 0 || n <= 0 ) {
		return;
	}

	const float *in = input.getChannelPointer( 0 );
	const int inRate = info.sampleRate > 0 ? info.sampleRate : CAPTURE_RATE;
	const double step = (double)inRate / (double)CAPTURE_RATE;

	long long added = 0;
	double phase = capture.phase;
	float previous = capture.previous;

	for ( int i = 0; i < n; i++ ) {
		const float x = in[i];
		while ( phase < 1.0 ) {
			float v = previous + ( x - previous ) * (float)phase;
			v = std::clamp( v * 32767.0f, -32768.0f, 32767.0f );
			if ( capture.queue.push( (std::int16_t)v ) ) {
				added++;
			} else {
				capture.dropped.fetch_add( 1, std::memory_order_relaxed );
			}
			phase += step;
		}
		phase -= 1.0;
		previous = x;
	}

	capture.phase = phase;
	capture.previous = previous;
	capture.pushed.fetch_add( added, std::memory_order_release );
}

void CloseCapture()
{
	if ( capture.devices && capture.open ) {
		try {
			capture.devices->stop();
		} catch ( ... ) {
		}
	}
	capture.open = false;
}
#endif

} // namespace

/*
===============================================================================

	SNDDMA

===============================================================================
*/

extern "C" int SNDDMA_Init( void )
{
	if ( playback.inited ) {
		return 1;
	}

	qeacp_cvar_t *devSamps = Cvar_Get( "s_masDevSamps", "0", QEACP_CVAR_ARCHIVE | QEACP_CVAR_LATCH );
	Cvar_SetDescription( devSamps, "MakeASound: device block size in frames to ask for (0 = 512)" );
	qeacp_cvar_t *mixSamps = Cvar_Get( "s_masMixSamps", "0", QEACP_CVAR_ARCHIVE | QEACP_CVAR_LATCH );
	Cvar_SetDescription( mixSamps, "MakeASound: mixer ring size in mono samples (0 = as sdl_snd.c sizes it)" );
#ifdef USE_VOIP
	qeacp_cvar_t *captureCvar = Cvar_Get( "s_masCapture", "1", QEACP_CVAR_ARCHIVE | QEACP_CVAR_LATCH );
	Cvar_SetDescription( captureCvar, "MakeASound: allow VoIP audio capture" );
#endif

	Com_Printf( "Opening the MakeASound audio output...\n" );

	try {
		playback.devices = std::make_unique<MakeASound::DeviceManager>();
		playback.backendName = MakeASound::getBackendName( playback.devices->getBackend() );

		auto device = playback.devices->getDefaultOutputDevice();
		if ( !device.isValid() || device.outputChannels <= 0 ) {
			Com_Printf( "MakeASound: no audio output device\n" );
			playback.devices.reset();
			return 0;
		}

		const int rate = PickRate( device );
		const int requestedBlock = Cvar_VariableIntegerValue( "s_masDevSamps" );
		const int block = requestedBlock > 0 ? std::clamp( requestedBlock, 32, 8192 ) : DEFAULT_BLOCK;

		// sdl_snd.c's ring: ten device buffers of interleaved samples, with
		// its default buffer for the rate (bigger than the block asked for
		// here, which keeps the ring well beyond s_mixahead)
		int samples = Cvar_VariableIntegerValue( "s_masMixSamps" );
		if ( samples <= 0 ) {
			samples = std::max( SdlDefaultDeviceSamples( rate ), block ) * RING_CHANNELS * 10;
		}
		samples -= samples % RING_CHANNELS;
		samples = std::max( samples, 1024 );

		playback.ring = static_cast<float *>( std::calloc( (std::size_t)samples, sizeof( float ) ) );
		if ( !playback.ring ) {
			Com_Printf( "MakeASound: out of memory for the mixer ring\n" );
			playback.devices.reset();
			return 0;
		}
		playback.ringFrames = samples / RING_CHANNELS;
		playback.rate = rate;
		playback.readFrame.store( 0 );
		playback.consumed.store( 0 );
		playback.gain.store( 1.0f );
		playback.resamplePhase = 0.0;

		MakeASound::StreamConfig config;
		config.output = MakeASound::StreamParameters( device, false, std::min( RING_CHANNELS, device.outputChannels ) );
		config.sampleRate = rate;
		config.maxBlockSize = block;
		config.options = MakeASound::StreamOptions {};
		config.options->streamName = "ioquake3";

		playback.devices->setAutoRecover( true );

		auto err = playback.devices->start( config, RenderOutput );
		if ( err != MakeASound::Error::NoError ) {
			Com_Printf( "MakeASound: could not open '%s': %s\n", device.name.c_str(),
				MakeASound::getErrorMessage( err ).c_str() );
			playback.devices.reset();
			std::free( playback.ring );
			playback.ring = nullptr;
			return 0;
		}

		playback.deviceName = device.name;

		const int streamRate = playback.devices->getStreamSampleRate();
		Com_Printf( "MakeASound output:\n" );
		Com_Printf( "  Backend:  %s\n", playback.backendName.c_str() );
		Com_Printf( "  Device:   %s\n", playback.deviceName.c_str() );
		Com_Printf( "  Format:   float32, %d of %d device channels\n",
			std::min( RING_CHANNELS, device.outputChannels ), device.outputChannels );
		Com_Printf( "  Freq:     %d (stream %d)\n", rate, streamRate );
		Com_Printf( "  Block:    %d (asked for %d)\n", playback.devices->getStreamBlockSize(), block );
		Com_Printf( "  Latency:  %d frames\n", playback.devices->getStreamLatency() );
		Com_Printf( "  Ring:     %d frames\n", playback.ringFrames );
		if ( streamRate > 0 && streamRate != rate ) {
			Com_Printf( "MakeASound: the device runs at %d Hz, resampling from %d Hz\n", streamRate, rate );
		}
	} catch ( const std::exception &e ) {
		Com_Printf( "MakeASound: could not open an audio device: %s\n", e.what() );
		playback.devices.reset();
		std::free( playback.ring );
		playback.ring = nullptr;
		return 0;
	} catch ( ... ) {
		Com_Printf( "MakeASound: could not open an audio device\n" );
		playback.devices.reset();
		std::free( playback.ring );
		playback.ring = nullptr;
		return 0;
	}

	dma.channels = RING_CHANNELS;
	dma.samples = playback.ringFrames * RING_CHANNELS;
	dma.fullsamples = playback.ringFrames;
	dma.submission_chunk = 1;
	dma.samplebits = 32;
	dma.isfloat = 1;
	dma.speed = playback.rate;
	dma.buffer = reinterpret_cast<unsigned char *>( playback.ring );

	const double now = NowMs();
	playback.lastConsumed = 0;
	playback.lastProgressMs = now;
	playback.lastPaceMs = now;
	playback.paceRemainder = 0.0;
	playback.lastNotifyPollMs = now;
	playback.stalled = false;

#ifdef USE_VOIP
	capture.enabled = false;
	capture.reportedFailure = false;
	if ( !Cvar_VariableIntegerValue( "s_masCapture" ) ) {
		Com_Printf( "MakeASound audio capture disabled by user ('+set s_masCapture 1' to enable)\n" );
	}
#ifdef USE_MUMBLE
	else if ( Cvar_VariableIntegerValue( "cl_useMumble" ) ) {
		Com_Printf( "MakeASound audio capture disabled for Mumble support\n" );
	}
#endif
	else {
		capture.enabled = true;
		Com_Printf( "MakeASound audio capture enabled (opened when VoIP starts sending)\n" );
	}
#endif

	playback.inited = true;
	Com_Printf( "MakeASound audio initialized.\n" );
	return 1;
}

/*
===============
SNDDMA_GetDMAPos

The device's read position in mono samples. While the device pulls nothing it
is moved by the wall clock instead (see the top of the file).
===============
*/
extern "C" int SNDDMA_GetDMAPos( void )
{
	if ( !playback.inited ) {
		return 0;
	}

	const double now = NowMs();
	PollNotifications( now );

	const long long consumed = playback.consumed.load( std::memory_order_acquire );
	if ( consumed != playback.lastConsumed ) {
		playback.lastConsumed = consumed;
		playback.lastProgressMs = now;
		if ( playback.stalled ) {
			playback.stalled = false;
			Com_DPrintf( "MakeASound: the device is pulling audio again\n" );
		}
	} else if ( !playback.stalled && now - playback.lastProgressMs > STALL_MS ) {
		playback.stalled = true;
		playback.lastPaceMs = playback.lastProgressMs + STALL_MS;
		playback.paceRemainder = 0.0;
		Com_DPrintf( "MakeASound: the device stopped pulling audio, pacing the mixer by the clock\n" );
	}

	if ( playback.stalled ) {
		const double frames = ( now - playback.lastPaceMs ) * playback.rate / 1000.0 + playback.paceRemainder;
		playback.lastPaceMs = now;
		int whole = (int)frames;
		playback.paceRemainder = frames - whole;
		// never more than half the ring per call, or S_GetSoundtime would
		// miss a wrap and the sound clock would jump back
		whole = std::min( whole, playback.ringFrames / 2 );
		if ( whole > 0 ) {
			int pos = playback.readFrame.load( std::memory_order_acquire );
			const int next = ( pos + whole ) % playback.ringFrames;
			// a failure means the callback moved it: the device is back
			playback.readFrame.compare_exchange_strong( pos, next, std::memory_order_acq_rel );
		}
	}

	return playback.readFrame.load( std::memory_order_acquire ) * RING_CHANNELS;
}

extern "C" void SNDDMA_Shutdown( void )
{
	Com_Printf( "Closing the MakeASound audio device...\n" );

#ifdef USE_VOIP
	CloseCapture();
	capture.devices.reset();
#endif

	if ( playback.devices ) {
		try {
			playback.devices->stop();
		} catch ( ... ) {
		}
		playback.devices.reset();
	}

	std::free( playback.ring );
	playback.ring = nullptr;
	playback.ringFrames = 0;
	dma.buffer = nullptr;
	playback.inited = false;

	Com_Printf( "MakeASound audio shut down.\n" );
}

// The mixer only paints ahead of the read position: nothing to lock.
extern "C" void SNDDMA_BeginPainting( void )
{
}

extern "C" void SNDDMA_Submit( void )
{
}

#ifdef USE_VOIP
extern "C" void SNDDMA_StartCapture( void )
{
	if ( !playback.inited || !capture.enabled || capture.open ) {
		return;
	}

	try {
		if ( !capture.devices ) {
			capture.devices = std::make_unique<MakeASound::DeviceManager>();
		}

		auto device = capture.devices->getDefaultInputDevice();
		if ( !device.isValid() || device.inputChannels <= 0 ) {
			if ( !capture.reportedFailure ) {
				Com_Printf( "MakeASound: no audio capture device, VoIP sends silence\n" );
				capture.reportedFailure = true;
			}
			return;
		}

		// the stream is stopped: the queue's both ends are this thread's now
		std::int16_t discard;
		while ( capture.queue.pop( discard ) ) {
		}
		capture.pushed.store( 0 );
		capture.popped = 0;
		capture.dropped.store( 0 );
		capture.phase = 0.0;
		capture.previous = 0.0f;

		MakeASound::StreamConfig config;
		config.input = MakeASound::StreamParameters( device, true, 1 );
		config.sampleRate = MakeASound::deviceSupportsSampleRate( device, CAPTURE_RATE ) ? CAPTURE_RATE : PickRate( device );
		config.maxBlockSize = DEFAULT_BLOCK;
		config.options = MakeASound::StreamOptions {};
		config.options->streamName = "ioquake3 VoIP";

		capture.devices->setAutoRecover( true );

		auto err = capture.devices->start( config, RenderCapture );
		if ( err != MakeASound::Error::NoError ) {
			if ( !capture.reportedFailure ) {
				Com_Printf( "MakeASound: could not open capture device '%s': %s\n", device.name.c_str(),
					MakeASound::getErrorMessage( err ).c_str() );
				capture.reportedFailure = true;
			}
			return;
		}

		capture.open = true;
		Com_Printf( "MakeASound capture device opened: '%s' at %d Hz\n", device.name.c_str(),
			capture.devices->getStreamSampleRate() );
	} catch ( const std::exception &e ) {
		Com_Printf( "MakeASound: could not open a capture device: %s\n", e.what() );
		capture.reportedFailure = true;
	} catch ( ... ) {
		Com_Printf( "MakeASound: could not open a capture device\n" );
		capture.reportedFailure = true;
	}
}

extern "C" int SNDDMA_AvailableCaptureSamples( void )
{
	if ( !capture.open ) {
		return 0;
	}
	const long long available = capture.pushed.load( std::memory_order_acquire ) - capture.popped;
	return (int)std::min<long long>( available, (long long)CAPTURE_QUEUE_SAMPLES );
}

extern "C" void SNDDMA_Capture( int samples, unsigned char *data )
{
	// cl_main.c's buffer is int16_t, so this is aligned for it
	auto *dst = reinterpret_cast<std::int16_t *>( data );
	int i = 0;
	if ( capture.open ) {
		for ( ; i < samples; i++ ) {
			if ( !capture.queue.pop( dst[i] ) ) {
				break;
			}
		}
		capture.popped += i;
	}
	for ( ; i < samples; i++ ) {
		dst[i] = 0;
	}
}

extern "C" void SNDDMA_StopCapture( void )
{
	if ( capture.open ) {
		const int dropped = capture.dropped.load( std::memory_order_relaxed );
		if ( dropped > 0 ) {
			Com_DPrintf( "MakeASound: capture dropped %d samples\n", dropped );
		}
	}
	CloseCapture();
}

extern "C" void SNDDMA_MasterGain( float val )
{
	playback.gain.store( val, std::memory_order_relaxed );
}
#endif
