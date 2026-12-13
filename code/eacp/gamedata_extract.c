/*
===========================================================================
gamedata_extract.c - ioquake3-eacp's game data setup (code/eacp/GameData.cpp):
one member out of a gzip'd tar that starts some bytes into a file.

What regression/fetch_demo_data.sh does with `tail -c +N | tar xz member`,
for the installer fallback: id's linuxq3ademo-1.11-6.x86.gz.sh is a makeself
shell header followed by a gzip'd tarball holding demoq3/pak0.pk3.

The gzip wrapper is read here rather than by zlib, whose internal copy is
built with NO_GZIP: the header is skipped by hand and the deflate stream
behind it inflated raw. The trailer (CRC and length) is not checked; the
caller verifies what comes out by size and SHA-256.
===========================================================================
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "eacp_bridge.h"

#define TAR_BLOCK	512
#define IN_CHUNK	65536

typedef struct {
	FILE		*in;
	z_stream	stream;
	unsigned char	inBuffer[ IN_CHUNK ];
	int			ended;
	int			failed;
} inflater_t;

static int ReadByte( FILE *f )
{
	return fgetc( f );
}

/* Skips the gzip member header (RFC 1952). Returns 0 on success. */
static int SkipGzipHeader( FILE *f )
{
	unsigned char header[ 10 ];
	int flags, c;

	if( fread( header, 1, sizeof( header ), f ) != sizeof( header ) )
		return -1;

	if( header[ 0 ] != 0x1f || header[ 1 ] != 0x8b || header[ 2 ] != 8 )
		return -1;

	flags = header[ 3 ];

	if( flags & 4 ) {	/* FEXTRA */
		int lo = ReadByte( f ), hi = ReadByte( f );
		long length;

		if( lo == EOF || hi == EOF )
			return -1;

		length = lo | ( hi << 8 );

		if( fseek( f, length, SEEK_CUR ) != 0 )
			return -1;
	}

	if( flags & 8 ) {	/* FNAME */
		do { c = ReadByte( f ); } while( c != 0 && c != EOF );
		if( c == EOF )
			return -1;
	}

	if( flags & 16 ) {	/* FCOMMENT */
		do { c = ReadByte( f ); } while( c != 0 && c != EOF );
		if( c == EOF )
			return -1;
	}

	if( flags & 2 ) {	/* FHCRC */
		if( ReadByte( f ) == EOF || ReadByte( f ) == EOF )
			return -1;
	}

	return 0;
}

/* Inflates exactly `size` bytes into out (NULL to discard). Returns 0 when
   all of them came out. */
static int InflateBytes( inflater_t *inf, unsigned char *out, size_t size )
{
	unsigned char scratch[ 8192 ];

	while( size > 0 ) {
		size_t want = size;
		unsigned char *target = out;
		size_t produced;
		int result;

		if( !out ) {
			target = scratch;
			if( want > sizeof( scratch ) )
				want = sizeof( scratch );
		}

		if( inf->ended || inf->failed )
			return -1;

		if( inf->stream.avail_in == 0 ) {
			size_t got = fread( inf->inBuffer, 1, sizeof( inf->inBuffer ), inf->in );

			if( got == 0 ) {
				inf->failed = 1;
				return -1;
			}

			inf->stream.next_in = inf->inBuffer;
			inf->stream.avail_in = (uInt)got;
		}

		if( want > 0x40000000u )
			want = 0x40000000u;

		inf->stream.next_out = target;
		inf->stream.avail_out = (uInt)want;

		result = inflate( &inf->stream, Z_NO_FLUSH );

		if( result == Z_STREAM_END )
			inf->ended = 1;
		else if( result != Z_OK && result != Z_BUF_ERROR ) {
			inf->failed = 1;
			return -1;
		}

		produced = want - inf->stream.avail_out;

		if( out )
			out += produced;

		size -= produced;

		if( inf->ended && size > 0 )
			return -1;
	}

	return 0;
}

static unsigned long ParseOctal( const char *field, int length )
{
	unsigned long value = 0;
	int i;

	for( i = 0; i < length && field[ i ]; i++ ) {
		if( field[ i ] == ' ' )
			continue;
		if( field[ i ] < '0' || field[ i ] > '7' )
			break;
		value = value * 8 + (unsigned long)( field[ i ] - '0' );
	}

	return value;
}

/* The member's name with any leading "./" dropped, ustar prefix included. */
static void MemberName( const unsigned char *header, char *out, size_t size )
{
	char name[ 101 ], prefix[ 156 ];
	const char *p;

	memcpy( name, header, 100 );
	name[ 100 ] = '\0';

	prefix[ 0 ] = '\0';
	if( !memcmp( header + 257, "ustar", 5 ) ) {
		memcpy( prefix, header + 345, 155 );
		prefix[ 155 ] = '\0';
	}

	if( prefix[ 0 ] )
		snprintf( out, size, "%s/%s", prefix, name );
	else
		snprintf( out, size, "%s", name );

	p = out;
	while( p[ 0 ] == '.' && p[ 1 ] == '/' )
		p += 2;

	if( p != out )
		memmove( out, p, strlen( p ) + 1 );
}

int QEACP_ExtractTarGzMember( const char *archivePath, long offset,
	const char *member, const char *outPath )
{
	inflater_t *inf;
	unsigned char header[ TAR_BLOCK ];
	int status = -1;

	inf = calloc( 1, sizeof( *inf ) );
	if( !inf )
		return -1;

	inf->in = fopen( archivePath, "rb" );
	if( !inf->in ) {
		free( inf );
		return -1;
	}

	if( fseek( inf->in, offset, SEEK_SET ) != 0 || SkipGzipHeader( inf->in ) != 0 )
		goto done;

	if( inflateInit2( &inf->stream, -MAX_WBITS ) != Z_OK )
		goto done;

	for( ;; ) {
		char name[ 260 ];
		unsigned long size, padded;
		int i, empty = 1;

		if( InflateBytes( inf, header, TAR_BLOCK ) != 0 )
			break;

		for( i = 0; i < TAR_BLOCK; i++ )
			if( header[ i ] ) { empty = 0; break; }

		if( empty )
			break;	/* the end-of-archive blocks: not found */

		MemberName( header, name, sizeof( name ) );
		size = ParseOctal( (const char *)header + 124, 12 );
		padded = ( size + TAR_BLOCK - 1 ) / TAR_BLOCK * TAR_BLOCK;

		/* a regular file ('0' or the old NUL) of the wanted name */
		if( ( header[ 156 ] == '0' || header[ 156 ] == '\0' ) && !strcmp( name, member ) ) {
			FILE *out = fopen( outPath, "wb" );
			unsigned char *buffer;
			unsigned long left = size;

			if( !out )
				break;

			buffer = malloc( IN_CHUNK );
			if( !buffer ) {
				fclose( out );
				break;
			}

			while( left > 0 ) {
				size_t piece = left > IN_CHUNK ? IN_CHUNK : left;

				if( InflateBytes( inf, buffer, piece ) != 0 ||
					fwrite( buffer, 1, piece, out ) != piece )
					break;

				left -= (unsigned long)piece;
			}

			free( buffer );

			if( fclose( out ) != 0 )
				left = 1;

			if( left == 0 )
				status = 0;
			else
				remove( outPath );

			break;
		}

		if( InflateBytes( inf, NULL, padded ) != 0 )
			break;
	}

	inflateEnd( &inf->stream );

done:
	fclose( inf->in );
	free( inf );
	return status;
}
