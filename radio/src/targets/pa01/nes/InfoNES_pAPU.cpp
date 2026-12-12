/*===================================================================*/
/*                                                                   */
/*  InfoNES_pAPU.cpp : InfoNES Sound Emulation Function              */
/*                                                                   */
/*  2000/05/29  InfoNES Project ( based on DarcNES and NesterJ )     */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/*  Include files                                                    */
/*-------------------------------------------------------------------*/
#include "K6502.h"
#include "K6502_rw.h"
#include "InfoNES_System.h"
#include "InfoNES_pAPU.h"

/*-------------------------------------------------------------------*/
/*   APU Event resources                                             */
/*-------------------------------------------------------------------*/

struct ApuEvent_t ApuEventQueue[ APU_EVENT_MAX ];
int  cur_event;
// Register writes need the cycle within the whole frame, including steps
// across scanlines. The CPU's per-step carry alone only spans a scanline.
static unsigned frameStartCycle;

/*-------------------------------------------------------------------*/
/*   APU Register Write Functions                                    */
/*-------------------------------------------------------------------*/

#define APU_WRITEFUNC(name, evtype) \
void ApuWrite##name(WORD addr, BYTE value) \
{ \
  if (cur_event >= APU_EVENT_MAX) return; \
  ApuEventQueue[cur_event].time = K6502_GetCycles() - frameStartCycle; \
  ApuEventQueue[cur_event].type = APUET_W_##evtype; \
  ApuEventQueue[cur_event].data = value; \
  cur_event++; \
}

APU_WRITEFUNC(C1a, C1A);
APU_WRITEFUNC(C1b, C1B);
APU_WRITEFUNC(C1c, C1C);
APU_WRITEFUNC(C1d, C1D);

APU_WRITEFUNC(C2a, C2A);
APU_WRITEFUNC(C2b, C2B);
APU_WRITEFUNC(C2c, C2C);
APU_WRITEFUNC(C2d, C2D);

APU_WRITEFUNC(C3a, C3A);
APU_WRITEFUNC(C3b, C3B);
APU_WRITEFUNC(C3c, C3C);
APU_WRITEFUNC(C3d, C3D);

APU_WRITEFUNC(C4a, C4A);
APU_WRITEFUNC(C4b, C4B);
APU_WRITEFUNC(C4c, C4C);
APU_WRITEFUNC(C4d, C4D);

APU_WRITEFUNC(C5a, C5A);
APU_WRITEFUNC(C5b, C5B);
APU_WRITEFUNC(C5c, C5C);
APU_WRITEFUNC(C5d, C5D);

APU_WRITEFUNC(Control, CTRL);

ApuWritefunc pAPUSoundRegs[20] = 
{
  ApuWriteC1a,
  ApuWriteC1b,
  ApuWriteC1c,
  ApuWriteC1d,
  ApuWriteC2a,
  ApuWriteC2b,
  ApuWriteC2c,
  ApuWriteC2d,
  ApuWriteC3a,
  ApuWriteC3b,
  ApuWriteC3c,
  ApuWriteC3d,
  ApuWriteC4a,
  ApuWriteC4b,
  ApuWriteC4c,
  ApuWriteC4d,
  ApuWriteC5a,
  ApuWriteC5b,
  ApuWriteC5c,
  ApuWriteC5d,
};

/*-------------------------------------------------------------------*/
/*   APU resources                                                   */
/*-------------------------------------------------------------------*/

BYTE wave_buffers[5][735];      /* 44100 / 60 = 735 samples per sync */

BYTE ApuCtrl;
BYTE ApuCtrlNew;

/*-------------------------------------------------------------------*/
/*   APU Quality resources                                           */
/*-------------------------------------------------------------------*/

int ApuQuality;

DWORD ApuPulseMagic;
DWORD ApuTriangleMagic;
unsigned int ApuSamplesPerSync;
unsigned int ApuCyclesPerSample;
unsigned int ApuSampleRate;

struct ApuQualityData_t 
{
  DWORD pulse_magic;
  DWORD triangle_magic;
  unsigned int samples_per_sync;
  unsigned int cycles_per_sample;
  unsigned int sample_rate;
} ApuQual[] = {
  { 0xa2567000, 0xa2567000, 183, 164, 11025 },
  { 0x512b3800, 0x512b3800, 367,  82, 22050 },
  { 0x289d9c00, 0x289d9c00, 735,  41, 44100 },
};

struct ApuFrameClock {
  unsigned phase = 0;

  bool tick(unsigned rate)
  {
    phase += rate;
    if (phase < ApuSampleRate) return false;
    phase -= ApuSampleRate;
    return true;
  }
};

struct ApuEnvelope {
  unsigned divider = 0;
  unsigned decay = 0;
  bool restart = false;

  void clock(BYTE control)
  {
    if (restart) {
      restart = false;
      decay = 15;
    } else if (divider) {
      --divider;
      return;
    } else if (decay) {
      --decay;
    } else if (control & 0x20) {
      decay = 15;
    }
    divider = control & 0x0f;
  }

  unsigned volume(BYTE control) const
  {
    return control & 0x10 ? control & 0x0f : decay;
  }
};

struct ApuSweep {
  unsigned divider = 0;
  bool reload = false;

  static int target(int period, BYTE control, int negateBias)
  {
    const int delta = period >> (control & 7);
    return control & 0x08 ? period - delta - negateBias : period + delta;
  }

  bool clock(DWORD& period, BYTE control, int negateBias)
  {
    const int next = target(period, control, negateBias);
    const bool update = divider == 0 && (control & 0x80) && (control & 7) &&
                        period >= 8 && next >= 0 && next <= 0x7ff;
    if (!divider || reload) {
      divider = (control >> 4) & 7;
      reload = false;
    } else {
      --divider;
    }
    if (update) period = next;
    return update;
  }
};

static ApuEnvelope pulse1Envelope, pulse2Envelope, noiseEnvelope;
static ApuSweep pulse1Sweep, pulse2Sweep;
static ApuFrameClock pulse1Quarter, pulse2Quarter, noiseQuarter;
static ApuFrameClock pulse1Half, pulse2Half, noiseHalf;

static DWORD pulseStep(DWORD period)
{
  return period < 8 ? 0 : (ApuPulseMagic / (period + 1)) * 2;
}

/*-------------------------------------------------------------------*/
/*  Rectangle Wave #1 resources                                      */
/*-------------------------------------------------------------------*/
BYTE ApuC1a, ApuC1b, ApuC1c, ApuC1d;

const BYTE* ApuC1Wave;
DWORD ApuC1Skip;
DWORD ApuC1Index;
BYTE  ApuC1Atl;
DWORD ApuC1Freq;   

/*-------------------------------------------------------------------*/
/*  Rectangle Wave #2 resources                                      */
/*-------------------------------------------------------------------*/
BYTE ApuC2a, ApuC2b, ApuC2c, ApuC2d;

const BYTE* ApuC2Wave;
DWORD ApuC2Skip;
DWORD ApuC2Index;
BYTE  ApuC2Atl;   
DWORD ApuC2Freq;   

/*-------------------------------------------------------------------*/
/*  Triangle Wave resources                                          */
/*-------------------------------------------------------------------*/
static BYTE ApuC3a, ApuC3b, ApuC3c, ApuC3d;

DWORD ApuC3Skip;
DWORD ApuC3Index;
BYTE  ApuC3Atl;
static unsigned ApuC3Llc;                   /* Linear Length Counter */
static unsigned trianglePeriod()
{
  return ((ApuC3d & 7) << 8) | ApuC3c;
}

static bool triangleReload;
static ApuFrameClock triangleQuarter, triangleHalf;

/*-------------------------------------------------------------------*/
/*  Noise resources                                                  */
/*-------------------------------------------------------------------*/
BYTE ApuC4a, ApuC4b, ApuC4c, ApuC4d;

DWORD ApuC4Sr;                                     /* Shift register */
static int noiseTimer;
BYTE  ApuC4Atl;

/*-------------------------------------------------------------------*/
/*  DPCM resources                                                   */
/*-------------------------------------------------------------------*/
BYTE  ApuC5Looping;
BYTE  ApuC5CurByte;
BYTE  ApuC5DpcmValue;

int   ApuC5Freq;
int   ApuC5Phaseacc;

WORD  ApuC5Address, ApuC5CacheAddr;
int   ApuC5DmaLength, ApuC5CacheDmaLength;

/*-------------------------------------------------------------------*/
/*  Wave Data                                                        */
/*-------------------------------------------------------------------*/
static constexpr BYTE pulseWaves[4][8] = {
  { 0, 17,  0,  0,  0,  0,  0,  0},
  { 0, 17, 17,  0,  0,  0,  0,  0},
  { 0, 17, 17, 17, 17,  0,  0,  0},
  {17,  0,  0, 17, 17, 17, 17, 17},
};

BYTE triangle_50[0x20] = {
  0x00, 0x10, 0x20, 0x30,
  0x40, 0x50, 0x60, 0x70,
  0x80, 0x90, 0xa0, 0xb0,
  0xc0, 0xd0, 0xe0, 0xf0,
  0xff, 0xef, 0xdf, 0xcf,
  0xbf, 0xaf, 0x9f, 0x8f,
  0x7f, 0x6f, 0x5f, 0x4f,
  0x3f, 0x2f, 0x1f, 0x0f,
};

/*-------------------------------------------------------------------*/
/*  Active Time Left Data                                            */
/*-------------------------------------------------------------------*/
BYTE ApuAtl[0x20] = 
{
  10, 254, 20,  2, 40,  4, 80,  6, 160,  8, 60, 10, 14, 12, 26, 14,
  12,  16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30,
};

/*-------------------------------------------------------------------*/
/* Noise Frequency Lookup Table                                      */
/*-------------------------------------------------------------------*/
DWORD ApuNoiseFreq[ 16 ] =
{
     4,    8,   16,   32,   64,   96,  128,  160,
   202,  254,  380,  508,  762, 1016, 2034, 4068
};

/*-------------------------------------------------------------------*/
/* DMC Transfer Clocks Table                                          */
/*-------------------------------------------------------------------*/
DWORD ApuDpcmCycles[ 16 ] = 
{
  428, 380, 340, 320, 286, 254, 226, 214,
  190, 160, 142, 128, 106,  85,  72,  54
};

/*===================================================================*/
/*                                                                   */
/*      ApuRenderingWave1() : Rendering Rectangular Wave #1          */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/* Write registers of rectangular wave #1                            */
/*-------------------------------------------------------------------*/

int ApuWriteWave1( int cycles, int event )
{
    /* APU Reg Write Event */
    while ( ( event < cur_event ) && ( ApuEventQueue[event].time < cycles ) ) 
    {
      if ( ( ApuEventQueue[event].type & APUET_MASK ) == APUET_C1 ) 
      {
	switch ( ApuEventQueue[event].type & 0x03 ) 
        {
	case 0:
	  ApuC1a    = ApuEventQueue[event].data;
	  ApuC1Wave = pulseWaves[ApuC1a >> 6];
	  break;

	case 1:
	  ApuC1b    = ApuEventQueue[event].data;
	  pulse1Sweep.reload = true;
	  break;
	  
	case 2:
	  ApuC1c = ApuEventQueue[event].data;
	  ApuC1Freq = ( ( ( (WORD)ApuC1d & 0x07 ) << 8 ) + ApuC1c );
	  ApuC1Skip = pulseStep(ApuC1Freq);
	  break;

	case 3:
	  ApuC1d = ApuEventQueue[event].data;
	  ApuC1Freq = ( ( ( (WORD)ApuC1d & 0x07 ) << 8 ) + ApuC1c );
	  if (ApuCtrlNew & (1 << 0)) ApuC1Atl = ApuAtl[ApuC1d >> 3];
	  ApuC1Skip = pulseStep(ApuC1Freq);
	  ApuC1Index = 0;
	  pulse1Envelope.restart = true;
	  break;
	}
      } 
      else if ( ApuEventQueue[event].type == APUET_W_CTRL ) 
      {
	ApuCtrlNew = ApuEventQueue[event].data;

	if( !(ApuEventQueue[event].data&(1<<0)) ) {
	  ApuC1Atl = 0;
	}
      }
      event++;
    }
    return event;
}

/*-------------------------------------------------------------------*/
/* Rendering rectangular wave #1                                     */
/*-------------------------------------------------------------------*/

static void renderPulse(int (*writeRegisters)(int, int), BYTE* output,
                        const BYTE*& wave, BYTE& control, BYTE& sweepControl,
                        BYTE& length, DWORD& period, DWORD& step, DWORD& phase,
                        ApuEnvelope& envelope, ApuSweep& sweep,
                        ApuFrameClock& quarter, ApuFrameClock& half,
                        unsigned channelMask, int negateBias)
{
  int cycles = 0;
  int event = 0;
  ApuCtrlNew = ApuCtrl;
  for (unsigned i = 0; i < ApuSamplesPerSync; ++i) {
    cycles += ApuCyclesPerSample;
    event = writeRegisters(cycles, event);
    if (quarter.tick(240)) envelope.clock(control);
    if (half.tick(120)) {
      if (length && !(control & 0x20)) --length;
      if (sweep.clock(period, sweepControl, negateBias)) step = pulseStep(period);
    }

    phase = (phase + step) & 0x1fffffff;
    const bool audible = (ApuCtrlNew & channelMask) && length && period >= 8 &&
                         ApuSweep::target(period, sweepControl, negateBias) <= 0x7ff;
    output[i] = audible ? wave[phase >> 26] * envelope.volume(control) : 0;
  }
}

void ApuRenderingWave1()
{
  renderPulse(ApuWriteWave1, wave_buffers[0], ApuC1Wave, ApuC1a, ApuC1b,
              ApuC1Atl, ApuC1Freq, ApuC1Skip, ApuC1Index, pulse1Envelope,
              pulse1Sweep, pulse1Quarter, pulse1Half, 0x01, 1);
}

/*===================================================================*/
/*                                                                   */
/*      ApuRenderingWave2() : Rendering Rectangular Wave #2          */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/* Write registers of rectangular wave #2                           */
/*-------------------------------------------------------------------*/

int ApuWriteWave2( int cycles, int event )
{
    /* APU Reg Write Event */
    while ( ( event < cur_event ) && ( ApuEventQueue[event].time < cycles ) ) 
    {
      if ( ( ApuEventQueue[event].type & APUET_MASK ) == APUET_C2 ) 
      {
	switch ( ApuEventQueue[event].type & 0x03 ) 
        {
	case 0:
	  ApuC2a    = ApuEventQueue[event].data;
	  ApuC2Wave = pulseWaves[ApuC2a >> 6];
	  break;

	case 1:
	  ApuC2b    = ApuEventQueue[event].data;
	  pulse2Sweep.reload = true;
	  break;
	  
	case 2:
	  ApuC2c = ApuEventQueue[event].data;
	  ApuC2Freq = ( ( ( (WORD)ApuC2d & 0x07 ) << 8 ) + ApuC2c );
	  ApuC2Skip = pulseStep(ApuC2Freq);
	  break;

	case 3:
	  ApuC2d = ApuEventQueue[event].data;
	  ApuC2Freq = ( ( ( (WORD)ApuC2d & 0x07 ) << 8 ) + ApuC2c );
	  if (ApuCtrlNew & (1 << 1)) ApuC2Atl = ApuAtl[ApuC2d >> 3];
	  ApuC2Skip = pulseStep(ApuC2Freq);
	  ApuC2Index = 0;
	  pulse2Envelope.restart = true;
	  break;
	}
      } 
      else if ( ApuEventQueue[event].type == APUET_W_CTRL ) 
      {
	ApuCtrlNew = ApuEventQueue[event].data;

	if( !(ApuEventQueue[event].data&(1<<1)) ) {
	  ApuC2Atl = 0;
	}
      }
      event++;
    }
    return event;
}

/*-------------------------------------------------------------------*/
/* Rendering rectangular wave #2                                     */
/*-------------------------------------------------------------------*/

void ApuRenderingWave2()
{
  renderPulse(ApuWriteWave2, wave_buffers[1], ApuC2Wave, ApuC2a, ApuC2b,
              ApuC2Atl, ApuC2Freq, ApuC2Skip, ApuC2Index, pulse2Envelope,
              pulse2Sweep, pulse2Quarter, pulse2Half, 0x02, 0);
}

/*===================================================================*/
/*                                                                   */
/*      ApuRenderingWave3() : Rendering Triangle Wave                */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/* Write registers of triangle wave #3                              */
/*-------------------------------------------------------------------*/

int ApuWriteWave3( int cycles, int event )
{
  /* APU Reg Write Event */
  while (( event < cur_event ) && ( ApuEventQueue[event].time < cycles ) ) 
  {
    if ( ( ApuEventQueue[event].type & APUET_MASK ) == APUET_C3 ) 
    {
      switch ( ApuEventQueue[event].type & 3 ) 
      {
      case 0:
	ApuC3a = ApuEventQueue[event].data;
	break;

      case 1:
	ApuC3b = ApuEventQueue[event].data;
	break;

      case 2:
	ApuC3c = ApuEventQueue[event].data;
	ApuC3Skip = ApuTriangleMagic / (trianglePeriod() + 1);
	break;

      case 3:
	ApuC3d = ApuEventQueue[event].data;
	if (ApuCtrlNew & 0x04) ApuC3Atl = ApuAtl[ApuC3d >> 3];
	ApuC3Skip = ApuTriangleMagic / (trianglePeriod() + 1);
	triangleReload = true;
      }
    } else if ( ApuEventQueue[event].type == APUET_W_CTRL ) {
      ApuCtrlNew = ApuEventQueue[event].data;

      if( !(ApuEventQueue[event].data&(1<<2)) ) {
	ApuC3Atl = 0;
	ApuC3Llc = 0;
      }
    }
    event++;
  }
  return event;
}

/*-------------------------------------------------------------------*/
/* Rendering triangle wave #3                                        */
/*-------------------------------------------------------------------*/

void ApuRenderingWave3( void )
{
  int cycles = 0;
  int event = 0;
      
  /* note: 41 CPU cycles occur between increments of i */
  ApuCtrlNew = ApuCtrl;
  for ( unsigned int i = 0; i < ApuSamplesPerSync; i++) 
  {
    /* Write registers */
    cycles += ApuCyclesPerSample;
    event = ApuWriteWave3( cycles, event );

    if (triangleQuarter.tick(240)) {
      if (triangleReload) ApuC3Llc = ApuC3a & 0x7f;
      else if (ApuC3Llc) --ApuC3Llc;
      if (!(ApuC3a & 0x80)) triangleReload = false;
    }
    if (triangleHalf.tick(120) && ApuC3Atl && !(ApuC3a & 0x80)) --ApuC3Atl;

    // The DAC holds the last triangle level when its sequencer stops.
    if (ApuC3Atl && ApuC3Llc && trianglePeriod() >= 2)
      ApuC3Index = (ApuC3Index + ApuC3Skip) & 0x1fffffff;
    wave_buffers[2][i] = triangle_50[ApuC3Index >> 24];
  }
}

/*===================================================================*/
/*                                                                   */
/*      ApuRenderingWave4() : Rendering Noise                        */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/* Write registers of noise channel #4                              */
/*-------------------------------------------------------------------*/

int ApuWriteWave4( int cycles, int event )
{
  /* APU Reg Write Event */
  while ( (event < cur_event) && (ApuEventQueue[event].time < cycles) ) 
  {
    if ( ( ApuEventQueue[event].type & APUET_MASK ) == APUET_C4 ) 
    {
      switch (ApuEventQueue[event].type & 3) {
      case 0:
	ApuC4a = ApuEventQueue[event].data;
	break;

      case 1:
	ApuC4b = ApuEventQueue[event].data;
	break;

      case 2:
	ApuC4c = ApuEventQueue[event].data;
	break;

      case 3:
	ApuC4d = ApuEventQueue[event].data;
	if (ApuCtrlNew & 0x08) ApuC4Atl = ApuAtl[ApuC4d >> 3];
	noiseEnvelope.restart = true;
      }
    } else if (ApuEventQueue[event].type == APUET_W_CTRL) {
      ApuCtrlNew = ApuEventQueue[event].data;

      if( !(ApuEventQueue[event].data&(1<<3)) ) {
	ApuC4Atl = 0;
      }
    } 
    event++;
  }
  return event;
}

/*-------------------------------------------------------------------*/
/* Rendering noise channel #4                                        */
/*-------------------------------------------------------------------*/

void ApuRenderingWave4(void)
{
  int cycles = 0;
  int event = 0;

  ApuCtrlNew = ApuCtrl;
  for ( unsigned int i = 0; i < ApuSamplesPerSync; i++ ) 
  {
    /* Write registers */
    cycles += ApuCyclesPerSample;
    event = ApuWriteWave4( cycles, event );

    if (noiseQuarter.tick(240)) noiseEnvelope.clock(ApuC4a);
    if (noiseHalf.tick(120) && ApuC4Atl && !(ApuC4a & 0x20)) --ApuC4Atl;

    noiseTimer -= static_cast<int>(ApuCyclesPerSample);
    const unsigned tap = (ApuC4c & 0x80) ? 6 : 1;
    while (noiseTimer <= 0) {
      noiseTimer += static_cast<int>(ApuNoiseFreq[ApuC4c & 0x0f]);
      const DWORD feedback = (ApuC4Sr ^ (ApuC4Sr >> tap)) & 1;
      ApuC4Sr = (ApuC4Sr >> 1) | (feedback << 14);
    }
    wave_buffers[3][i] = (ApuCtrlNew & 0x08) && ApuC4Atl && !(ApuC4Sr & 1)
                           ? noiseEnvelope.volume(ApuC4a) : 0;
  }
}

/*===================================================================*/
/*                                                                   */
/*      ApuRenderingWave5() : Rendering DPCM channel #5              */
/*                                                                   */
/*===================================================================*/

/*-------------------------------------------------------------------*/
/* Write registers of DPCM channel #5                               */
/*-------------------------------------------------------------------*/

int ApuWriteWave5( int cycles, int event )
{
  /* APU Reg Write Event */
  while ( (event < cur_event) && (ApuEventQueue[event].time < cycles) ) 
  {
    if ( ( ApuEventQueue[event].type & APUET_MASK ) == APUET_C5 ) 
    {
      switch (ApuEventQueue[event].type & 3) {
      case 0:
	ApuC5Freq    = ApuDpcmCycles[ApuEventQueue[event].data & 0x0f];
	ApuC5Looping = ApuEventQueue[event].data & 0x40;
	break;
      case 1:
	ApuC5DpcmValue = ApuEventQueue[event].data & 0x7f;
	break;
      case 2:
	ApuC5CacheAddr = 0xC000 + (WORD)( ApuEventQueue[event].data << 6 );
	break;
      case 3:
	ApuC5CacheDmaLength = ( ( ApuEventQueue[event].data << 4 ) + 1 ) << 3;
	break;
      }
    } else if (ApuEventQueue[event].type == APUET_W_CTRL) {
      ApuCtrlNew = ApuEventQueue[event].data;

      if( !(ApuEventQueue[event].data&(1<<4)) ) {
	ApuC5DmaLength = 0;
      } else if (!ApuC5DmaLength) {
	ApuC5Address   = ApuC5CacheAddr;
	ApuC5DmaLength = ApuC5CacheDmaLength;
      }
    }
    event++;
  }
  return event;
}

/*-------------------------------------------------------------------*/
/* Rendering DPCM channel #5                                         */
/*-------------------------------------------------------------------*/

void ApuRenderingWave5(void)
{
  int cycles = 0;
  int event = 0;

  ApuCtrlNew = ApuCtrl;
  for ( unsigned int i = 0; i < ApuSamplesPerSync; i++ ) 
  {
    /* Write registers */
    cycles += ApuCyclesPerSample;
    event = ApuWriteWave5( cycles, event );

    if (ApuC5DmaLength) ApuC5Phaseacc -= static_cast<int>(ApuCyclesPerSample);
    while (ApuC5DmaLength && ApuC5Phaseacc <= 0) {
      ApuC5Phaseacc += ApuC5Freq;
      if (!(ApuC5DmaLength & 7)) {
        ApuC5CurByte = K6502_Read(ApuC5Address);
        ApuC5Address = ApuC5Address == 0xffff ? 0x8000 : ApuC5Address + 1;
      }
      if (ApuC5CurByte & 1) {
        if (ApuC5DpcmValue <= 125) ApuC5DpcmValue += 2;
      } else if (ApuC5DpcmValue >= 2) {
        ApuC5DpcmValue -= 2;
      }
      ApuC5CurByte >>= 1;
      if (!--ApuC5DmaLength && ApuC5Looping) {
        ApuC5Address = ApuC5CacheAddr;
        ApuC5DmaLength = ApuC5CacheDmaLength;
      }
    }

    // The sample reader stops at the end of a sample, but its DAC holds level.
    wave_buffers[4][i] = ApuC5DpcmValue;
  }
}


/*===================================================================*/
/*                                                                   */
/*     InfoNES_pApuVsync() : Callback Function per Vsync             */
/*                                                                   */
/*===================================================================*/

void InfoNES_pAPUVsync(void)
{
  ApuRenderingWave1();
  ApuRenderingWave2();
  ApuRenderingWave3();
  ApuRenderingWave4();
  ApuRenderingWave5();
    
  ApuCtrl = ApuCtrlNew;
    
  InfoNES_SoundOutput(ApuSamplesPerSync, 
		      wave_buffers[0], wave_buffers[1], wave_buffers[2], 
		      wave_buffers[3], wave_buffers[4]);

  frameStartCycle = K6502_GetCycles();
  cur_event = 0;
}

/*===================================================================*/
/*                                                                   */
/*            InfoNES_pApuInit() : Initialize pApu                   */
/*                                                                   */
/*===================================================================*/

void InfoNES_pAPUInit(void)
{
  /* Sound Hardware Init */
  InfoNES_SoundInit();

  ApuQuality = pAPU_QUALITY - 1;            // 1: 22050, 2: 44100 [samples/sec]

  ApuPulseMagic      = ApuQual[ ApuQuality ].pulse_magic;
  ApuTriangleMagic   = ApuQual[ ApuQuality ].triangle_magic;
  ApuSamplesPerSync  = ApuQual[ ApuQuality ].samples_per_sync;
  ApuCyclesPerSample = ApuQual[ ApuQuality ].cycles_per_sample;
  ApuSampleRate      = ApuQual[ ApuQuality ].sample_rate;
	
  InfoNES_SoundOpen( ApuSamplesPerSync, ApuSampleRate );

  /*-------------------------------------------------------------------*/
  /* Initialize Rectangular, Noise Wave's Regs                         */
  /*-------------------------------------------------------------------*/
  ApuCtrl = ApuCtrlNew = 0;
  ApuC1Wave = pulseWaves[0];
  ApuC2Wave = pulseWaves[0];

  ApuC1a = ApuC1b = ApuC1c = ApuC1d = 0;
  ApuC2a = ApuC2b = ApuC2c = ApuC2d = 0;
  ApuC4a = ApuC4b = ApuC4c = ApuC4d = 0;

  ApuC1Skip = ApuC2Skip = 0;
  ApuC1Index = ApuC2Index = 0;
  ApuC1Atl = ApuC2Atl = ApuC4Atl = 0;
  ApuC1Freq = ApuC2Freq = 0;
  ApuC4Sr = 1;
  noiseTimer = 0;
  pulse1Envelope = pulse2Envelope = noiseEnvelope = {};
  pulse1Sweep = pulse2Sweep = {};
  pulse1Quarter = pulse2Quarter = noiseQuarter = {};
  pulse1Half = pulse2Half = noiseHalf = {};

  /*-------------------------------------------------------------------*/
  /*   Initialize Triangle Wave's Regs                                 */
  /*-------------------------------------------------------------------*/
  ApuC3a = ApuC3b = ApuC3c = ApuC3d = 0;
  ApuC3Skip = ApuC3Index = 0;
  ApuC3Atl = ApuC3Llc = 0;
  triangleReload = false;
  triangleQuarter = triangleHalf = {};

  /*-------------------------------------------------------------------*/
  /*   Initialize DPCM's Regs                                          */
  /*-------------------------------------------------------------------*/
  ApuC5Looping = ApuC5CurByte = ApuC5DpcmValue = 0;
  ApuC5Freq = ApuDpcmCycles[0];
  ApuC5Phaseacc = 0;
  ApuC5Address = ApuC5CacheAddr = 0xc000;
  ApuC5DmaLength = 0;
  ApuC5CacheDmaLength = 8;

  /*-------------------------------------------------------------------*/
  /*   Initialize Wave Buffers                                         */
  /*-------------------------------------------------------------------*/
  InfoNES_MemorySet( (void *)wave_buffers[0], 0, 735 );  
  InfoNES_MemorySet( (void *)wave_buffers[1], 0, 735 );  
  InfoNES_MemorySet( (void *)wave_buffers[2], 0, 735 );  
  InfoNES_MemorySet( (void *)wave_buffers[3], 0, 735 );  
  InfoNES_MemorySet( (void *)wave_buffers[4], 0, 735 );  

  frameStartCycle = 0;
  cur_event = 0;
}

/*===================================================================*/
/*                                                                   */
/*            InfoNES_pApuDone() : Finalize pApu                     */
/*                                                                   */
/*===================================================================*/

void InfoNES_pAPUDone(void)
{
  InfoNES_SoundClose();
}

/*
 * End of InfoNES_pAPU.cpp
 */
