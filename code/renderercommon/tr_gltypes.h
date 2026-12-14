/*
===========================================================================
Copyright (C) 1999-2005 Id Software, Inc.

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
/*
** tr_gltypes.h -- the GL types and enum values renderergl2 is written in.
**
** There is no OpenGL in the build: renderergl2 runs on its eacp RHI
** (renderergl2/eacp/), which reads these values as plain identifiers for
** formats, blend factors, filters and the like (tr_rhi.h). This header
** replaces qgl.h and the SDL_opengl.h it pulled in, and defines only what the
** compiled renderer code uses. The values are the Khronos ones
** (GL/glcorearb.h, GL/glext.h), so they still read as GL.
*/

#ifndef TR_GLTYPES_H
#define TR_GLTYPES_H

#include <stddef.h>

typedef unsigned int	GLenum;
typedef unsigned char	GLboolean;
typedef int				GLint;
typedef unsigned int	GLuint;
typedef int				GLsizei;
typedef ptrdiff_t		GLsizeiptr;
typedef float			GLfloat;
typedef char			GLchar;

#define GL_FALSE                                     0
#define GL_TRUE                                      1
#define GL_NO_ERROR                                  0

// buffer bits (RHI_Clear, RHI_BlitFramebuffer)
#define GL_DEPTH_BUFFER_BIT                          0x00000100
#define GL_COLOR_BUFFER_BIT                          0x00004000

// primitives
#define GL_TRIANGLES                                 0x0004

// depth function
#define GL_LEQUAL                                    0x0203

// blend factors
#define GL_ZERO                                      0
#define GL_ONE                                       1
#define GL_SRC_COLOR                                 0x0300
#define GL_ONE_MINUS_SRC_COLOR                       0x0301
#define GL_SRC_ALPHA                                 0x0302
#define GL_ONE_MINUS_SRC_ALPHA                       0x0303
#define GL_DST_ALPHA                                 0x0304
#define GL_ONE_MINUS_DST_ALPHA                       0x0305
#define GL_DST_COLOR                                 0x0306
#define GL_ONE_MINUS_DST_COLOR                       0x0307
#define GL_SRC_ALPHA_SATURATE                        0x0308

// draw buffers and faces
#define GL_BACK_LEFT                                 0x0402
#define GL_BACK_RIGHT                                0x0403
#define GL_FRONT                                     0x0404
#define GL_BACK                                      0x0405

// queries (glGetIntegerv, glGetString)
#define GL_MAX_TEXTURE_SIZE                          0x0D33
#define GL_UNPACK_ALIGNMENT                          0x0CF5
#define GL_PACK_ALIGNMENT                            0x0D05
#define GL_RENDERER                                  0x1F01
#define GL_VERSION                                   0x1F02
#define GL_EXTENSIONS                                0x1F03
#define GL_MAX_TEXTURE_IMAGE_UNITS                   0x8872
#define GL_MAX_SAMPLES                               0x8D57

// texture targets
#define GL_TEXTURE_2D                                0x0DE1
#define GL_TEXTURE_CUBE_MAP                          0x8513
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X               0x8515
#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Z               0x851A

// data types
#define GL_BYTE                                      0x1400
#define GL_UNSIGNED_BYTE                             0x1401
#define GL_SHORT                                     0x1402
#define GL_UNSIGNED_SHORT                            0x1403
#define GL_UNSIGNED_INT                              0x1405
#define GL_FLOAT                                     0x1406
#define GL_UNSIGNED_SHORT_4_4_4_4                    0x8033
#define GL_UNSIGNED_SHORT_5_6_5                      0x8363

// pixel formats
#define GL_STENCIL_INDEX                             0x1901
#define GL_DEPTH_COMPONENT                           0x1902
#define GL_RED                                       0x1903
#define GL_ALPHA                                     0x1906
#define GL_RGB                                       0x1907
#define GL_RGBA                                      0x1908
#define GL_LUMINANCE                                 0x1909
#define GL_LUMINANCE_ALPHA                           0x190A
#define GL_RG                                        0x8227
#define GL_DEPTH_STENCIL                             0x84F9

// internal formats
#define GL_ALPHA8                                    0x803C
#define GL_ALPHA16                                   0x803E
#define GL_LUMINANCE8                                0x8040
#define GL_LUMINANCE16                               0x8042
#define GL_LUMINANCE8_ALPHA8                         0x8045
#define GL_LUMINANCE16_ALPHA16                       0x8048
#define GL_RGB5                                      0x8050
#define GL_RGB8                                      0x8051
#define GL_RGB16                                     0x8054
#define GL_RGBA4                                     0x8056
#define GL_RGBA8                                     0x8058
#define GL_RGBA16                                    0x805B
#define GL_DEPTH_COMPONENT16                         0x81A5
#define GL_DEPTH_COMPONENT16_ARB                     0x81A5
#define GL_DEPTH_COMPONENT24                         0x81A6
#define GL_DEPTH_COMPONENT24_ARB                     0x81A6
#define GL_DEPTH_COMPONENT32                         0x81A7
#define GL_DEPTH_COMPONENT32_ARB                     0x81A7
#define GL_R32F                                      0x822E
#define GL_RGBA16F                                   0x881A
#define GL_RGBA16F_ARB                               0x881A
#define GL_RGB16F_ARB                                0x881B
#define GL_DEPTH24_STENCIL8                          0x88F0
#define GL_SRGB_EXT                                  0x8C40
#define GL_SRGB8_EXT                                 0x8C41
#define GL_SRGB_ALPHA_EXT                            0x8C42
#define GL_SRGB8_ALPHA8_EXT                          0x8C43
#define GL_SLUMINANCE_ALPHA_EXT                      0x8C44
#define GL_SLUMINANCE8_ALPHA8_EXT                    0x8C45
#define GL_SLUMINANCE_EXT                            0x8C46
#define GL_SLUMINANCE8_EXT                           0x8C47
#define GL_STENCIL_INDEX8                            0x8D48

// compressed formats (S3TC, RGTC, BPTC)
#define GL_RGB4_S3TC                                 0x83A1
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT              0x83F0
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT             0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT             0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT             0x83F3
#define GL_COMPRESSED_SRGB_S3TC_DXT1_EXT             0x8C4C
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT       0x8C4D
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT       0x8C4E
#define GL_COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT       0x8C4F
#define GL_COMPRESSED_RED_RGTC1                      0x8DBB
#define GL_COMPRESSED_SIGNED_RED_RGTC1               0x8DBC
#define GL_COMPRESSED_RG_RGTC2                       0x8DBD
#define GL_COMPRESSED_SIGNED_RG_RGTC2                0x8DBE
#define GL_COMPRESSED_RGBA_BPTC_UNORM_ARB            0x8E8C
#define GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM_ARB      0x8E8D
#define GL_COMPRESSED_RGB_BPTC_SIGNED_FLOAT_ARB      0x8E8E
#define GL_COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT_ARB    0x8E8F

// texture filters and wrap modes
#define GL_NEAREST                                   0x2600
#define GL_LINEAR                                    0x2601
#define GL_NEAREST_MIPMAP_NEAREST                    0x2700
#define GL_LINEAR_MIPMAP_NEAREST                     0x2701
#define GL_NEAREST_MIPMAP_LINEAR                     0x2702
#define GL_LINEAR_MIPMAP_LINEAR                      0x2703
#define GL_REPEAT                                    0x2901
#define GL_CLAMP_TO_EDGE                             0x812F

// depth clamp (sun shadow cascades)
#define GL_DEPTH_CLAMP                               0x864F

// framebuffer attachments
#define GL_COLOR_ATTACHMENT0                         0x8CE0
#define GL_COLOR_ATTACHMENT0_EXT                     0x8CE0
#define GL_DEPTH_ATTACHMENT                          0x8D00

// occlusion queries (flares)
#define GL_QUERY_RESULT                              0x8866
#define GL_SAMPLES_PASSED                            0x8914
#define GL_ANY_SAMPLES_PASSED                        0x8C2F

#endif // TR_GLTYPES_H
