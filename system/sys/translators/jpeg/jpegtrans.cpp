/*  The JPEG translator: reads JPEG pictures with libjpeg-turbo.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of version 2 of the GNU Library
 *  General Public License as published by the Free Software
 *  Foundation.
 */

#include <limits.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <new>
#include <vector>

#include <util/circularbuffer.h>
#include <translation/translator.h>

#include <jpeglib.h>

using namespace os;

/* AddData() only keeps the data; Read() decodes it, no more rows than it is
 * asked for, so that a large picture is not in memory twice. */
class JPEGTrans : public Translator
{
public:
	JPEGTrans();
	virtual ~JPEGTrans();

	virtual void     SetConfig( const Message& cConfig ) {}
	virtual status_t AddData( const void* pData, size_t nLen, bool bFinal );
	virtual ssize_t  AvailableDataSize();
	virtual ssize_t  Read( void* pData, size_t nLen );
	virtual void     Abort() {}
	virtual void     Reset() {}

private:
	/* What libjpeg calls. It only knows the members that it was given. */
	struct Source : public jpeg_source_mgr
	{
		size_t m_nSkip;		/* bytes to leave out that have not come yet */
		bool   m_bFinal;	/* no more data will come */
	};
	struct Error : public jpeg_error_mgr
	{
		jmp_buf m_sReturn;
	};
	static void    ErrorExit( j_common_ptr psInfo );
	static void    Nothing( j_decompress_ptr psInfo ) {}
	static boolean FillInput( j_decompress_ptr psInfo );
	static void    SkipInput( j_decompress_ptr psInfo, long nLen );

	void Decode( ssize_t nWanted );
	bool DecodeHeader();
	bool DecodeRow();
	void ConvertCMYK();

	enum { HEADER, START, ROWS, DONE, FAILED } m_eState;

	jpeg_decompress_struct m_sInfo;
	Error                  m_sError;
	Source                 m_sSource;
	std::vector<uint8_t>   m_cInput;
	std::vector<uint8_t>   m_cRow;
	CircularBuffer         m_cOutput;
};

/* libjpeg must not go on after an error */
void JPEGTrans::ErrorExit( j_common_ptr psInfo )
{
	psInfo->err->output_message( psInfo );
	longjmp( static_cast<Error*>( psInfo->err )->m_sReturn, 1 );
}

/* Called when all input was used. With false libjpeg goes back to where it can
 * begin again, and waits. */
boolean JPEGTrans::FillInput( j_decompress_ptr psInfo )
{
	static const JOCTET aEnd[] = { 0xff, JPEG_EOI };
	Source* psSource = static_cast<Source*>( psInfo->src );

	if( !psSource->m_bFinal )
	{
		return( FALSE );
	}
	/* The picture is cut off: it ends here, and the rest of it is grey. */
	psSource->next_input_byte = aEnd;
	psSource->bytes_in_buffer = sizeof( aEnd );
	return( TRUE );
}

void JPEGTrans::SkipInput( j_decompress_ptr psInfo, long nLen )
{
	Source* psSource = static_cast<Source*>( psInfo->src );

	if( nLen <= 0 )
	{
		return;
	}
	if( size_t( nLen ) > psSource->bytes_in_buffer )
	{
		psSource->m_nSkip = nLen - psSource->bytes_in_buffer;
		nLen = psSource->bytes_in_buffer;
	}
	psSource->next_input_byte += nLen;
	psSource->bytes_in_buffer -= nLen;
}

JPEGTrans::JPEGTrans()
{
	m_eState = HEADER;

	memset( &m_sInfo, 0, sizeof( m_sInfo ) );
	m_sInfo.err = jpeg_std_error( &m_sError );
	m_sError.error_exit = ErrorExit;

	if( setjmp( m_sError.m_sReturn ) )
	{
		jpeg_destroy_decompress( &m_sInfo );
		throw std::bad_alloc();
	}
	jpeg_create_decompress( &m_sInfo );

	m_sSource.next_input_byte = NULL;
	m_sSource.bytes_in_buffer = 0;
	m_sSource.init_source = Nothing;
	m_sSource.fill_input_buffer = FillInput;
	m_sSource.skip_input_data = SkipInput;
	m_sSource.resync_to_restart = jpeg_resync_to_restart;
	m_sSource.term_source = Nothing;
	m_sSource.m_nSkip = 0;
	m_sSource.m_bFinal = false;
	m_sInfo.src = &m_sSource;
}

JPEGTrans::~JPEGTrans()
{
	jpeg_destroy_decompress( &m_sInfo );
}

status_t JPEGTrans::AddData( const void* pData, size_t nLen, bool bFinal )
{
	const uint8_t* pBytes = static_cast<const uint8_t*>( pData );

	if( m_eState == FAILED )
	{
		return( ERR_INVALID_DATA );
	}
	if( m_eState == DONE || m_sSource.m_bFinal )
	{
		return( ERR_OK );
	}
	size_t nSkip = std::min( nLen, m_sSource.m_nSkip );

	m_sSource.m_nSkip -= nSkip;
	m_cInput.erase( m_cInput.begin(), m_cInput.end() - m_sSource.bytes_in_buffer );
	m_cInput.insert( m_cInput.end(), pBytes + nSkip, pBytes + nLen );
	m_sSource.next_input_byte = m_cInput.data();
	m_sSource.bytes_in_buffer = m_cInput.size();
	m_sSource.m_bFinal = bFinal;
	return( ERR_OK );
}

/* Returns false if it has to wait for more data. */
bool JPEGTrans::DecodeHeader()
{
	if( m_eState == HEADER )
	{
		if( jpeg_read_header( &m_sInfo, TRUE ) == JPEG_SUSPENDED )
		{
			return( false );
		}
		/* libjpeg makes our colours of all but those for printing. */
		bool bCMYK = m_sInfo.jpeg_color_space == JCS_CMYK || m_sInfo.jpeg_color_space == JCS_YCCK;

		m_sInfo.out_color_space = bCMYK ? JCS_CMYK : JCS_EXT_BGRA;
		m_eState = START;
	}
	/* Of a picture in several passes this reads all. */
	if( !jpeg_start_decompress( &m_sInfo ) )
	{
		return( false );
	}

	/* More than 8 bits for a colour would need other functions, and the
	 * size of a frame has to fit into an int. */
	if( m_sInfo.data_precision > 8 ||
		uint64_t( m_sInfo.output_width ) * m_sInfo.output_height > INT_MAX / 4 )
	{
		fprintf( stderr, "JPEG: a picture of %u x %u with %d bits is not supported\n",
			m_sInfo.output_width, m_sInfo.output_height, m_sInfo.data_precision );
		m_eState = FAILED;
		return( false );
	}

	BitmapHeader sHeader = {};
	BitmapFrameHeader sFrame = {};

	sHeader.bh_header_size = sizeof( sHeader );
	sHeader.bh_bounds = IRect( 0, 0, m_sInfo.output_width - 1, m_sInfo.output_height - 1 );
	sHeader.bh_frame_count = 1;
	sHeader.bh_bytes_per_row = m_sInfo.output_width * 4;
	sHeader.bh_color_space = CS_RGB32;

	sFrame.bf_header_size = sizeof( sFrame );
	sFrame.bf_data_size = size_t( m_sInfo.output_width ) * 4 * m_sInfo.output_height;
	sFrame.bf_color_space = CS_RGB32;
	sFrame.bf_bytes_per_row = sHeader.bh_bytes_per_row;
	sFrame.bf_frame = sHeader.bh_bounds;

	m_cRow.resize( sHeader.bh_bytes_per_row );
	m_cOutput.Write( &sHeader, sizeof( sHeader ) );
	m_cOutput.Write( &sFrame, sizeof( sFrame ) );
	m_eState = ROWS;
	return( true );
}

/* Photoshop, and what follows it, writes these colours inverted, and says
 * that it was here with a marker of its own. */
void JPEGTrans::ConvertCMYK()
{
	int nInvert = m_sInfo.saw_Adobe_marker ? 0 : 255;

	for( size_t i = 0; i < m_cRow.size(); i += 4 )
	{
		int nCyan = m_cRow[i] ^ nInvert;
		int nMagenta = m_cRow[i + 1] ^ nInvert;
		int nYellow = m_cRow[i + 2] ^ nInvert;
		int nBlack = m_cRow[i + 3] ^ nInvert;

		m_cRow[i] = nYellow * nBlack / 255;
		m_cRow[i + 1] = nMagenta * nBlack / 255;
		m_cRow[i + 2] = nCyan * nBlack / 255;
		m_cRow[i + 3] = 255;
	}
}

/* Returns false if it has to wait for more data. */
bool JPEGTrans::DecodeRow()
{
	JSAMPROW pRow = m_cRow.data();

	if( jpeg_read_scanlines( &m_sInfo, &pRow, 1 ) != 1 )
	{
		return( false );
	}
	if( m_sInfo.out_color_space == JCS_CMYK )
	{
		ConvertCMYK();
	}
	m_cOutput.Write( m_cRow.data(), m_cRow.size() );
	if( m_sInfo.output_scanline == m_sInfo.output_height )
	{
		m_eState = DONE;
	}
	return( true );
}

/* Decodes until there are so many bytes to read, if it can. */
void JPEGTrans::Decode( ssize_t nWanted )
{
	if( setjmp( m_sError.m_sReturn ) )
	{
		m_eState = FAILED;
		return;
	}
	while( m_cOutput.Size() < nWanted && m_eState != DONE && m_eState != FAILED )
	{
		if( !( m_eState == ROWS ? DecodeRow() : DecodeHeader() ) )
		{
			break;
		}
	}
}

ssize_t JPEGTrans::AvailableDataSize()
{
	Decode( 1 );
	return( m_cOutput.Size() );
}

ssize_t JPEGTrans::Read( void* pData, size_t nLen )
{
	Decode( nLen );

	ssize_t nRead = m_cOutput.Read( pData, nLen );

	if( nRead == 0 && nLen > 0 && m_eState != DONE )
	{
		return( m_eState == FAILED ? ERR_INVALID_DATA : ERR_SUSPENDED );
	}
	return( nRead );
}

class JPEGNode : public TranslatorNode
{
public:
	virtual int Identify( const String& cSrcType, const String& cDstType, const void* pData, int nLen )
	{
		if( nLen < 3 )
		{
			return( TranslatorFactory::ERR_NOT_ENOUGH_DATA );
		}
		return( memcmp( pData, "\xff\xd8\xff", 3 ) == 0 ? 0 : int( TranslatorFactory::ERR_UNKNOWN_FORMAT ) );
	}
	virtual TranslatorInfo GetTranslatorInfo()
	{
		static TranslatorInfo sInfo = { "image/jpeg", TRANSLATOR_TYPE_IMAGE, 1.0f };
		return( sInfo );
	}
	virtual Translator* CreateTranslator()
	{
		return( new JPEGTrans );
	}
};

extern "C"
{
	int get_translator_count()
	{
		return( 1 );
	}

	TranslatorNode* get_translator_node( int nIndex )
	{
		static JPEGNode cNode;
		return( &cNode );
	}
}
