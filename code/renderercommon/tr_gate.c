/*
===========================================================================
This file is part of Quake III Arena source code.

Quake III Arena source code is free software; you can redistribute it
and/or modify it under the terms of the GNU General Public License as
published by the Free Software Foundation; either version 2 of the License,
or (at your option) any later version.

Quake III Arena source code is distributed in the hope that it will be
useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Quake III Arena source code; if not, write to the Free Software
Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
===========================================================================
*/
// tr_gate.c -- regression gate frame capture, see tr_gate.h
//
// Frames are hashed with XXH64 (seed 0) over the tightly packed RGB bytes of
// the backbuffer readback, bottom row first, exactly as glReadPixels returns
// them. That is before the hardware gamma ramp, which is never read back.
// The XXH64 code below is an independent implementation of Yann Collet's
// xxHash64 algorithm (reference implementation: BSD 2-Clause,
// https://github.com/Cyan4973/xxHash); it reproduces the reference test
// vectors (XXH64("", 0) = ef46db3751d8e999, XXH64("abc", 0) = 44bc2cf5ad770999).
//
// The writes go through stdio to an absolute directory, not through the
// engine's filesystem, because the gate's output lives outside fs_homepath.
// The cvar is CVAR_PROTECTED so neither a VM nor a server can set it.

#include <stdio.h>
#include <stdlib.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "tr_gate.h"

#ifdef __EMSCRIPTEN__
/*
The Web: a page cannot read a frame back inside it (eacp waits for the GPU
only on main()'s stack, never in the animation frame the engine runs in), so
R_GateEndFrame reads nothing there. It names the frame to the page instead,
Module.qeacpGateFrame(frame, width, height, writePng), and has the backend
show it without the gamma ramp (r_gatePresentRaw, read and cleared by
renderergl2/eacp/tr_rhi_eacp.cpp as it presents), so the canvas then holds
what RB_ReadPixels reads on the desktops. The page reads the canvas back once
the frame is drawn, in the same task (regression/web/, which hashes the
frames and writes the PNGs as this file does).
*/
int r_gatePresentRaw;

EM_JS( void, R_GateWebFrame, ( int frame, int width, int height, int writePng ), {
	if ( typeof Module['qeacpGateFrame'] === 'function' )
		Module['qeacpGateFrame']( frame, width, height, !!writePng );
} );
#endif

cvar_t *r_gateCapture;
static cvar_t *r_gateCaptureEvery;
static cvar_t *r_gateCaptureAll;

static FILE *gateHashes;
static char gateDir[MAX_OSPATH];
static int gateFrame;
static qboolean gateWorldScene;

/*
===============================================================================

XXH64

===============================================================================
*/

#define XXH_P1 0x9E3779B185EBCA87ULL
#define XXH_P2 0xC2B2AE3D27D4EB4FULL
#define XXH_P3 0x165667B19E3779F9ULL
#define XXH_P4 0x85EBCA77C2B2AE63ULL
#define XXH_P5 0x27D4EB2F165667C5ULL

static uint64_t XXH_Rotl( uint64_t x, int r ) {
	return ( x << r ) | ( x >> ( 64 - r ) );
}

static uint64_t XXH_Read64( const byte *p ) {
	return (uint64_t)p[0] | ( (uint64_t)p[1] << 8 ) | ( (uint64_t)p[2] << 16 ) | ( (uint64_t)p[3] << 24 ) |
		( (uint64_t)p[4] << 32 ) | ( (uint64_t)p[5] << 40 ) | ( (uint64_t)p[6] << 48 ) | ( (uint64_t)p[7] << 56 );
}

static uint32_t XXH_Read32( const byte *p ) {
	return (uint32_t)p[0] | ( (uint32_t)p[1] << 8 ) | ( (uint32_t)p[2] << 16 ) | ( (uint32_t)p[3] << 24 );
}

static uint64_t XXH_Round( uint64_t acc, uint64_t input ) {
	acc += input * XXH_P2;
	acc = XXH_Rotl( acc, 31 );
	return acc * XXH_P1;
}

static uint64_t XXH_MergeRound( uint64_t acc, uint64_t val ) {
	acc ^= XXH_Round( 0, val );
	return acc * XXH_P1 + XXH_P4;
}

static uint64_t XXH64( const byte *p, size_t len, uint64_t seed ) {
	const byte *end = p + len;
	uint64_t h;

	if ( len >= 32 ) {
		const byte *limit = end - 32;
		uint64_t v1 = seed + XXH_P1 + XXH_P2;
		uint64_t v2 = seed + XXH_P2;
		uint64_t v3 = seed;
		uint64_t v4 = seed - XXH_P1;

		do {
			v1 = XXH_Round( v1, XXH_Read64( p ) );
			v2 = XXH_Round( v2, XXH_Read64( p + 8 ) );
			v3 = XXH_Round( v3, XXH_Read64( p + 16 ) );
			v4 = XXH_Round( v4, XXH_Read64( p + 24 ) );
			p += 32;
		} while ( p <= limit );

		h = XXH_Rotl( v1, 1 ) + XXH_Rotl( v2, 7 ) + XXH_Rotl( v3, 12 ) + XXH_Rotl( v4, 18 );
		h = XXH_MergeRound( h, v1 );
		h = XXH_MergeRound( h, v2 );
		h = XXH_MergeRound( h, v3 );
		h = XXH_MergeRound( h, v4 );
	} else {
		h = seed + XXH_P5;
	}

	h += (uint64_t)len;

	while ( p + 8 <= end ) {
		h ^= XXH_Round( 0, XXH_Read64( p ) );
		h = XXH_Rotl( h, 27 ) * XXH_P1 + XXH_P4;
		p += 8;
	}

	if ( p + 4 <= end ) {
		h ^= (uint64_t)XXH_Read32( p ) * XXH_P1;
		h = XXH_Rotl( h, 23 ) * XXH_P2 + XXH_P3;
		p += 4;
	}

	while ( p < end ) {
		h ^= (uint64_t)( *p ) * XXH_P5;
		h = XXH_Rotl( h, 11 ) * XXH_P1;
		p++;
	}

	h ^= h >> 33;
	h *= XXH_P2;
	h ^= h >> 29;
	h *= XXH_P3;
	h ^= h >> 32;
	return h;
}

/*
===============================================================================

Uncompressed PNG (stored deflate blocks), no zlib dependency

===============================================================================
*/

static uint32_t gateCrcTable[256];

static void Gate_InitCrc( void ) {
	uint32_t n, c;
	int k;

	if ( gateCrcTable[1] ) {
		return;
	}
	for ( n = 0; n < 256; n++ ) {
		c = n;
		for ( k = 0; k < 8; k++ ) {
			c = ( c & 1 ) ? 0xEDB88320u ^ ( c >> 1 ) : c >> 1;
		}
		gateCrcTable[n] = c;
	}
}

typedef struct {
	FILE		*f;
	uint32_t	crc;		// running CRC of the current chunk
	uint32_t	adlerA, adlerB;	// running Adler-32 of the zlib payload
} gatePng_t;

static void Png_Bytes( gatePng_t *png, const byte *data, size_t len ) {
	size_t i;
	uint32_t c = png->crc;

	for ( i = 0; i < len; i++ ) {
		c = gateCrcTable[( c ^ data[i] ) & 0xff] ^ ( c >> 8 );
	}
	png->crc = c;
	fwrite( data, 1, len, png->f );
}

static void Png_Payload( gatePng_t *png, const byte *data, size_t len ) {
	size_t i;

	for ( i = 0; i < len; i++ ) {
		png->adlerA = ( png->adlerA + data[i] ) % 65521u;
		png->adlerB = ( png->adlerB + png->adlerA ) % 65521u;
	}
	Png_Bytes( png, data, len );
}

static void Png_U32( byte *out, uint32_t v ) {
	out[0] = (byte)( v >> 24 );
	out[1] = (byte)( v >> 16 );
	out[2] = (byte)( v >> 8 );
	out[3] = (byte)v;
}

static void Png_BeginChunk( gatePng_t *png, const char *type, uint32_t len ) {
	byte hdr[4];

	Png_U32( hdr, len );
	fwrite( hdr, 1, 4, png->f );
	png->crc = 0xFFFFFFFFu;
	Png_Bytes( png, (const byte *)type, 4 );
}

static void Png_EndChunk( gatePng_t *png ) {
	byte crc[4];

	Png_U32( crc, png->crc ^ 0xFFFFFFFFu );
	fwrite( crc, 1, 4, png->f );
}

// rgb is bottom-up and tightly packed; the PNG is written top-down
static void Gate_WritePNG( const char *path, const byte *rgb, int width, int height ) {
	static const byte signature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
	const size_t rowLen = (size_t)width * 3;
	const size_t rawLen = ( rowLen + 1 ) * height;
	const size_t numBlocks = ( rawLen + 65534 ) / 65535;
	const size_t zlen = 2 + numBlocks * 5 + rawLen + 4;
	size_t blockLeft = 0, emitted = 0;
	byte buf[13];
	gatePng_t png;
	int y;

	png.f = fopen( path, "wb" );
	if ( !png.f ) {
		ri.Printf( PRINT_WARNING, "r_gateCapture: can't write %s\n", path );
		return;
	}
	Gate_InitCrc();
	fwrite( signature, 1, sizeof( signature ), png.f );

	Png_BeginChunk( &png, "IHDR", 13 );
	Png_U32( buf, (uint32_t)width );
	Png_U32( buf + 4, (uint32_t)height );
	buf[8] = 8;		// bit depth
	buf[9] = 2;		// colour type RGB
	buf[10] = buf[11] = buf[12] = 0;
	Png_Bytes( &png, buf, 13 );
	Png_EndChunk( &png );

	Png_BeginChunk( &png, "IDAT", (uint32_t)zlen );
	buf[0] = 0x78;		// zlib: deflate, 32K window
	buf[1] = 0x01;		// no dictionary, check bits
	Png_Bytes( &png, buf, 2 );
	png.adlerA = 1;
	png.adlerB = 0;

	// every row is a filter byte (0) plus the pixels; split the stream into
	// stored blocks of at most 65535 bytes wherever it falls
	for ( y = height - 1; y >= 0; y-- ) {
		const byte filter = 0;
		const byte *row = rgb + (size_t)y * rowLen;
		size_t part = 0;	// 0: the filter byte, then the pixels

		while ( part < rowLen + 1 ) {
			size_t n;

			if ( !blockLeft ) {
				size_t blockLen = rawLen - emitted;
				if ( blockLen > 65535 ) {
					blockLen = 65535;
				}
				buf[0] = ( emitted + blockLen == rawLen ) ? 1 : 0;
				buf[1] = (byte)( blockLen & 0xff );
				buf[2] = (byte)( blockLen >> 8 );
				buf[3] = (byte)( ~blockLen & 0xff );
				buf[4] = (byte)( ( ~blockLen >> 8 ) & 0xff );
				Png_Bytes( &png, buf, 5 );
				blockLeft = blockLen;
			}

			if ( part == 0 ) {
				Png_Payload( &png, &filter, 1 );
				n = 1;
			} else {
				n = rowLen + 1 - part;
				if ( n > blockLeft ) {
					n = blockLeft;
				}
				Png_Payload( &png, row + part - 1, n );
			}
			part += n;
			blockLeft -= n;
			emitted += n;
		}
	}

	Png_U32( buf, ( png.adlerB << 16 ) | png.adlerA );
	Png_Bytes( &png, buf, 4 );
	Png_EndChunk( &png );

	Png_BeginChunk( &png, "IEND", 0 );
	Png_EndChunk( &png );

	fclose( png.f );
}

/*
===============================================================================

Capture

===============================================================================
*/

void R_GateRegister( void ) {
	r_gateCapture = ri.Cvar_Get( "r_gateCapture", "", CVAR_PROTECTED );
	ri.Cvar_SetDescription( r_gateCapture, "Regression gate: directory to append per-frame hashes (hashes.txt) to. Empty disables." );
	r_gateCaptureEvery = ri.Cvar_Get( "r_gateCaptureEvery", "30", CVAR_PROTECTED );
	ri.Cvar_SetDescription( r_gateCaptureEvery, "Regression gate: also write a PNG every N captured frames (0 = never)." );
	r_gateCaptureAll = ri.Cvar_Get( "r_gateCaptureAll", "0", CVAR_PROTECTED );
	ri.Cvar_SetDescription( r_gateCaptureAll, "Regression gate: capture frames without the 3D world too (menus, console), while set." );
}

void R_GateShutdown( void ) {
	if ( gateHashes ) {
		fclose( gateHashes );
		gateHashes = NULL;
	}
}

void R_GateMarkWorldScene( void ) {
	gateWorldScene = qtrue;
}

void R_GateEndFrame( gateReadPixels_t readPixels ) {
	const int width = glConfig.vidWidth;
	const int height = glConfig.vidHeight;
	const size_t rowLen = (size_t)width * 3;
	size_t offset = 0;
	byte *buffer, *rgb;
	int padlen, y;
	uint64_t hash;

	// only frames that drew the world: menus, the console and loading
	// screens run on wall-clock time. r_gateCaptureAll takes them anyway, for
	// a script that sets it around the frames it wants (gate.ps1 menu).
	if ( !gateWorldScene && !r_gateCaptureAll->integer ) {
		return;
	}
	gateWorldScene = qfalse;

#ifdef __EMSCRIPTEN__
	// read from the canvas by the page (above); no files written here
	(void)readPixels;
	(void)rowLen;
	(void)offset;
	r_gatePresentRaw = 1;
	R_GateWebFrame( gateFrame, width, height,
		r_gateCaptureEvery->integer > 0 && gateFrame % r_gateCaptureEvery->integer == 0 );
	gateFrame++;
	return;
#endif

	// a new directory restarts the frame count; reopening the same one after
	// RE_Shutdown (map change) continues it
	if ( Q_stricmp( gateDir, r_gateCapture->string ) ) {
		R_GateShutdown();
		Q_strncpyz( gateDir, r_gateCapture->string, sizeof( gateDir ) );
		gateFrame = 0;
	}

	if ( !gateHashes ) {
		char path[MAX_OSPATH];

		Com_sprintf( path, sizeof( path ), "%s/hashes.txt", gateDir );
		gateHashes = fopen( path, "a" );
		if ( !gateHashes ) {
			ri.Printf( PRINT_WARNING, "r_gateCapture: can't open %s, capture disabled\n", path );
			ri.Cvar_Set( "r_gateCapture", "" );
			gateDir[0] = '\0';
			return;
		}
		ri.Printf( PRINT_ALL, "r_gateCapture: hashing %dx%d frames into %s from frame %d\n", width, height, path, gateFrame );
	}

	buffer = readPixels( 0, 0, width, height, &offset, &padlen );
	rgb = buffer + offset;

	// drop the row padding so the hash and the PNG see packed RGB
	if ( padlen ) {
		for ( y = 1; y < height; y++ ) {
			memmove( rgb + y * rowLen, rgb + y * ( rowLen + padlen ), rowLen );
		}
	}

	hash = XXH64( rgb, rowLen * height, 0 );
	fprintf( gateHashes, "%d,%08x%08x\n", gateFrame, (unsigned int)( hash >> 32 ), (unsigned int)hash );
	fflush( gateHashes );

	if ( r_gateCaptureEvery->integer > 0 && gateFrame % r_gateCaptureEvery->integer == 0 ) {
		char path[MAX_OSPATH];

		Com_sprintf( path, sizeof( path ), "%s/frame%06d.png", gateDir, gateFrame );
		Gate_WritePNG( path, rgb, width, height );
	}

	ri.Hunk_FreeTempMemory( buffer );
	gateFrame++;
}
