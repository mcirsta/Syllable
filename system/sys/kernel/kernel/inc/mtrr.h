/* Variable MTRRs on i386. The guest regression test exercises the same
 * range planner without touching processor registers. */
#ifndef SYLLABLE_MTRR_H
#define SYLLABLE_MTRR_H

#define MTRR_VALID ( 1U << 11 )
#define CACHE_WC 1

struct i3MTRRDesc
{
	uint32_t nBaseLow;
	uint32_t nBaseHigh;
	uint32_t nMaskLow;
	uint32_t nMaskHigh;
};

struct i3MTRRDescrTable
{
	int nNumDesc;
	struct i3MTRRDesc sDesc[16];
};


/* Reserve only exact, naturally aligned ranges. Exhaustion, an overlap
 * with firmware or an unknown width leaves the original table intact. */
static inline bool reserve_wc( struct i3MTRRDescrTable *psTable, uint32_t nBase, uint32_t nSize, unsigned int nBits )
{
	if ( psTable->nNumDesc < 1 || psTable->nNumDesc > 16 || nBits < 32 || nBits > 52 || nBase < 0x100000 || !nSize ||
	     ( ( nBase | nSize ) & 4095 ) || nSize - 1 > ~nBase )
		return false;
	struct i3MTRRDescrTable sTable = *psTable;
	uint64_t nMask = ( 1ULL << nBits ) - 4096;
	for ( int i = 0; i < sTable.nNumDesc; ++i )
	{
		struct i3MTRRDesc *ps = &sTable.sDesc[i];
		if ( !( ps->nMaskLow & MTRR_VALID ) )
			continue;
		uint64_t nStart = ( ( uint64_t )ps->nBaseHigh << 32 ) | ( ps->nBaseLow & 0xfffff000U );
		uint64_t nRange = ( ( uint64_t )ps->nMaskHigh << 32 ) | ( ps->nMaskLow & 0xfffff000U );
		uint64_t nLength = ( nMask & ~nRange ) + 4096;
		if ( ( nLength & ( nLength - 1 ) ) || ( nStart & ( nLength - 1 ) ) ||
		     ( nStart < ( uint64_t )nBase + nSize && nBase < nStart + nLength ) )
			return false;
	}
	for ( int i = 0; i < sTable.nNumDesc && nSize; ++i )
	{
		struct i3MTRRDesc *ps = &sTable.sDesc[i];
		if ( ps->nMaskLow & MTRR_VALID )
			continue;
		uint32_t nBlock = nBase & -nBase;
		while ( nBlock > nSize )
			nBlock >>= 1;
		uint64_t nRange = nMask & ~( ( uint64_t )nBlock - 1 );
		ps->nBaseLow = nBase | CACHE_WC;
		ps->nBaseHigh = 0;
		ps->nMaskLow = ( uint32_t )nRange | MTRR_VALID;
		ps->nMaskHigh = nRange >> 32;
		nSize -= nBlock;
		nBase += nBlock;
	}
	if ( nSize )
		return false;
	*psTable = sTable;
	return true;
}

#endif
