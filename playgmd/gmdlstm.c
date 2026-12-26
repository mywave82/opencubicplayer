/* OpenCP Module Player
 * copyright (c) 2019-'26 Stian Skjelstad <stian.skjelstad@gmail.com>
 *
 * GMDPlay loader for ScreamTracker ][ modules
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
 */

#include "config.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "types.h"
#include "boot/plinkman.h"
#include "cpiface/cpiface.h"
#include "dev/mcp.h"
#include "filesel/filesystem.h"
#include "gmdplay.h"
#include "stuff/err.h"

/*
  Commands are tested against Scream Tracker v2.3 (stores files as v2.21)
  A Tempo/Speed                     - OK (cmdFineSpeed, cmdSpeed, cmdTempo - OCP has Speed and Tempo in reverse)
  B Break Pattern and Jump to order - OK (Goto, PreConfigures which order next break will jump to)
  C Break Pattern                   - OK (cmdBreak)
  D Volume Slide                    - OK (our wave-device makes ramps, instead of instant volume changes)
  E Portamento down                 - TODO
  F Portamento up                   - TODO
  G Portomento to                   - TODO
  H Vibrato                         - TODO
  I Tremor                          - OK (our wave-device makes ramps, instead of instant volume changes
  J Arpieggo                        - N/A
  K Portamento + volume slide       - N/A
  L Vibrato + volume slide          - N/A
 */

static uint16_t tempo_table[256] =
{
	  10, 1053,  826,  600,  375,  175,    4,    4,    4,    4,    4,    4,    4,    4,    4,    4,
	1256, 1176, 1100, 1025,  951,  876,  801,  726,  625,  550,  475,  400,  325,  250,  175,  100,
	1255, 1231, 1178, 1151, 1105, 1076, 1027, 1001,  952,  901,  875,  826,  802,  751,  727,  676,
	1256, 1256, 1230, 1201, 1178, 1151, 1130, 1101, 1076, 1053, 1027, 1002,  979,  952,  928,  901,
	1255, 1255, 1231, 1231, 1201, 1177, 1178, 1152, 1130, 1130, 1105, 1105, 1076, 1053, 1053, 1027,
	1255, 1255, 1255, 1231, 1231, 1201, 1201, 1178, 1178, 1178, 1151, 1151, 1130, 1130, 1105, 1105,
	1255, 1251, 1251, 1231, 1231, 1225, 1201, 1200, 1178, 1178, 1178, 1151, 1151, 1151, 1130, 1130,
	1255, 1255, 1255, 1255, 1231, 1231, 1231, 1231, 1201, 1201, 1201, 1201, 1178, 1177, 1177, 1178,
	1256, 1255, 1255, 1255, 1256, 1255, 1231, 1231, 1231, 1231, 1231, 1201, 1201, 1201, 1201, 1201,
	1255, 1255, 1255, 1255, 1255, 1255, 1231, 1231, 1231, 1231, 1231, 1201, 1201, 1201, 1201, 1201,
	1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1231, 1231, 1231, 1231, 1231, 1231, 1231, 1231,
	1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1231, 1231, 1231, 1231, 1231, 1231, 1231, 1231,
	1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1231, 1231, 1231, 1231, 1231, 1231, 1231, 1231,
	1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1231, 1231, 1231, 1231, 1231, 1231, 1231, 1231,
	1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255,
	1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255, 1255,
};

struct STMPattern
{
	uint8_t note;
	uint8_t instrument;
	uint8_t volume;
	uint8_t command;
	uint8_t parameters;
};

static inline int putcmd(uint8_t **p, uint8_t c, uint8_t d, const uint8_t *maxfill)
{
	if ((maxfill-*p) < 2)
	{
		return 1;
	}
	*(*p)++=c;
	*(*p)++=d;
	return 0;
}

OCP_INTERNAL int LoadSTM (struct cpifaceSessionAPI_t *cpifaceSession, struct gmdmodule *m, struct ocpfilehandle_t *file)
{
	unsigned int t,t2,i;
	uint8_t orders[128];
	int ordersn;
	uint32_t smppara[31];
	struct gmdpattern *pp;
	uint8_t *temptrack;

	struct __attribute__((packed))
	{
		char name[20];
		char tracker[8];
		uint8_t sig, type, maj, min, tempo, pats, gv;
		uint8_t reserved[13];
	} hdr;

	temptrack = malloc (sizeof(uint8_t)*64*(2+255));
	if (!temptrack)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Out of mem #6\n");
		return errAllocMem;
	}

	mpReset(m);

#ifdef STM_LOAD_DEBUG
	cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Reading header: %u bytes\n", (unsigned int)sizeof(hdr));
#endif

	if (file->read (file, &hdr, sizeof (hdr)) != sizeof (hdr))
	{
		free(temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] reading header failed\n");
		return errFileRead;
	}

	if (hdr.type != 2)
	{
		free(temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Not a module\n");
		return errFormStruc;
	}

	if (hdr.min <= 10)
	{
		hdr.gv = 64;
	} else if (hdr.gv > 64)
	{
		hdr.gv = 64;
	}

	if (hdr.pats>99)
	{
		free(temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] too many patterns\n");
		return errFormStruc;
	}

	if (hdr.pats==0)
	{
		free(temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] no patterns\n");
		return errFormMiss;
	}

	m->patnum=hdr.pats;

	memcpy(m->name, hdr.name, 20);
	m->name[20]=0;

	m->channum = 4;

	m->modsampnum=m->sampnum=m->instnum=31;
	if (hdr.min < 21)
	{
		ordersn = 64;
	} else {
		ordersn = 128;
	}
	m->tracknum=hdr.pats*(4+1)+1;
	m->options=MOD_S3M; /* we have Tremor with 00 parameters etc. */
	m->loopord=0;

	/* m->options|=MOD_MODPAN; */

	if (!mpAllocInstruments(m, m->instnum)||!mpAllocSamples(m, m->sampnum)||!mpAllocModSamples(m, m->modsampnum))
	{
		free(temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Out of mem #1\n");
		return errAllocMem;
	}

	for (i=0; i<31; i++)
	{
		struct gmdinstrument *ip;
		struct gmdsample *sp;
		struct sampleinfo *sip;
		unsigned int j;

		struct __attribute__((packed))
		{
			char dosname[12];
			uint8_t  type;
			uint8_t  disk;
			uint16_t sampptr;
			uint16_t length;
			uint16_t loopstart;
			uint16_t loopend;
			uint8_t volume;
			char d1[1];
			uint16_t c3spd;
			char d2[6];
		} sins;

#ifdef STM_LOAD_DEBUG
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Reading %u bytes of instrument %02d/31 header (@0x%08x)\n", (unsigned int)sizeof(sins), i + 1, (unsigned int)file->getpos (file));
#endif
		if (file->read (file, &sins, sizeof (sins)) != sizeof (sins))
		{
			free (temptrack);
			cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Reading instrument %02d/31 header failed\n", i+1);
			return errFileRead;
		}

		sins.sampptr   = uint16_little (sins.sampptr);
		sins.length    = uint16_little (sins.length);
		sins.loopstart = uint16_little (sins.loopstart);
		sins.loopend   = uint16_little (sins.loopend);
		sins.c3spd     = uint16_little (sins.c3spd);

		smppara[i]=sins.sampptr<<4;

		ip=&m->instruments[i];
		sp=&m->modsamples[i];
		sip=&m->samples[i];

		ip->name[0]=0;
		if (!sins.length)
			continue;
		if (sins.length > 64000)
		{ /* limitiation of Scream Tracker series */
			sins.length = 64000;
		}
		if (sins.type!=0)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] warning, non-PCM type sample\n");
		}

		sp->handle=i;
		for (j=0; j<128; j++)
			ip->samples[j]=i;
		memcpy(sp->name, sins.dosname, 12);
		sp->name[12]=0;
		sp->normnote=-cpifaceSession->mcpAPI->GetNote8363(sins.c3spd); // TODO, this seems off
		sp->stdvol=(sins.volume>0x3F)?0xFF:(sins.volume<<2);
		sp->stdpan=-1;
		sp->opt=0;

		if ((sins.loopstart >= sins.loopend) || (sins.loopstart >= sins.length))
		{
			sins.loopstart = 0;
			sins.loopend = 65535;
		} else if ((sins.loopend > sins.length) && (sins.loopend != 65535))
		{
			sins.loopend = sins.length;
		}

		sip->length=sins.length;
		sip->loopstart=sins.loopstart;
		sip->loopend=sins.loopend;
		sip->samprate=8363; // TODO, this seems off
		sip->type=0; //mcpSampUnsigned;

		if (sins.loopstart || (sins.loopend != 65535))
		{
			sip->type |= mcpSampLoop;
		}
	}


#ifdef STM_LOAD_DEBUG
	cpifaceSession->cpiDebug (cpifaceSession,  "[GMD/STM] Reading pattern orders, %u bytes\n", (unsigned int)m->patnum);
#endif
	if (file->read (file, orders, ordersn) != ordersn)
	{
		free (temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] reading orders failed\n");
		return errFileRead;
	}

#if 0
	for (t=m->patnum-1; (signed)t>=0; t--)
	{
		if (orders[t]<254)
			break;
		m->patnum--;
	}
#endif

	t2=0;
	for (t=0; t<ordersn; t++)
	{
		if (orders[t] == 255) /* End of song */
		{
			break;
		}
		if (orders[t]<hdr.pats) /* 99 = Ignore this entry */
		{
			t2 = t+1;
		}
	}

	m->endord = m->ordnum = t2;
	if (!m->ordnum)
	{
		free (temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] No orders\n");
		return errFormMiss;
	}

	if (!mpAllocTracks(m, m->tracknum)||!mpAllocPatterns(m, m->patnum)||!mpAllocOrders(m, m->ordnum))
	{
		free (temptrack);
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Out of mem #2\n");
		return errAllocMem;
	}

	for (t=0; t<t2; t++)
	{
		if (orders[t] == 255) /* End of song */
		{
			break;
		}
		if (orders[t]<hdr.pats) /* 99 = Ignore this entry */
		{
			/* does jump hit correct, if we have a hole in the series now? */
			m->orders[t]=orders[t];
		} else {
			m->orders[t]=0xffff;
		}
	}

	for (pp=m->patterns, t=0; t<m->patnum; pp++, t++)
	{
		pp->patlen=64;
		for (i=0; i<m->channum; i++)
		{
			pp->tracks[i]=t*(m->channum+1)+i;
		}
		pp->gtrack=t*(m->channum+1)+m->channum;
	}

	for (t=0; t<hdr.pats; t++)
	{
		unsigned int row;
		unsigned int j;
		/* we need to load the full-pattern, since we need to have data sorted by [channel][row], not [row][channel] */
		struct STMPattern pat[64][4];

#define putcmd(a,b,c)	do { if (putcmd (a,b,c, cpmax)) goto channel_fill_failed; } while(0)

		for (row=0; row < 64; row++)
		{
			for (j=0; j<4; j++)
			{
				if (ocpfilehandle_read_uint8 (file, &pat[row][j].note))
				{
					free (temptrack);
					cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] reading pattern data failed\n");
					return errFileRead;
				}
				switch (pat[row][j].note)
				{
					case 0xfb:
						pat[row][j].note = 0;    pat[row][j].instrument =  0; pat[row][j].volume =  0; pat[row][j].command = 0; pat[row][j].parameters = 0; break;
					case 0xfc:
						pat[row][j].note = 255;  pat[row][j].instrument = 32; pat[row][j].volume = 65; pat[row][j].command = 0; pat[row][j].parameters = 0; break;
					case 0xfd:
						pat[row][j].note = 0xfe; pat[row][j].instrument = 32; pat[row][j].volume = 65; pat[row][j].command = 0; pat[row][j].parameters = 0; break;
					default:
					{
						uint8_t insvol, volcmd;
						if (ocpfilehandle_read_uint8 (file, &insvol))
						{
							free (temptrack);
							cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] reading pattern data failed\n");
							return errFileRead;
						}

						if (ocpfilehandle_read_uint8 (file, &volcmd))
						{
							free (temptrack);
							cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] reading pattern data failed\n");
							return errFileRead;
						}

						if (ocpfilehandle_read_uint8 (file, &pat[row][j].parameters))
						{
							free (temptrack);
							cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] reading pattern data failed\n");
							return errFileRead;
						}

						pat[row][j].instrument = insvol >> 3;
						pat[row][j].volume = (insvol & 0x07) | ((volcmd & 0xf0) >> 1);
						pat[row][j].command = volcmd & 0x0f;
					}
				}
			}
		}

		for (j=0; j<m->channum; j++)
		{
			//char setorgpan=t==orders[0];
			struct gmdtrack *trk;
			uint16_t len;
			uint8_t *tp, *cp, *cpmax;

			tp=temptrack;
			cp=tp+2;
			cpmax=cp+255;

			for (row = 0; row < 64; row++)
			{
				int nte=-1, vol=-1, ins=-1;

				if (!row&&(t==orders[0]))
				{
					putcmd(&cp, cmdVolVibratoSetWave, 0x10);
					putcmd(&cp, cmdPitchVibratoSetWave, 0x10);
				}

				if (pat[row][j].note < 254)
				{
					// TonePortemento behaves differently on STM....
					//if (pat[row][j].command != 7)
					nte=(pat[row][j].note>>4)*12+(pat[row][j].note&0x0F)+36;
				} else if (pat[row][j].note == 254)
				{
					putcmd(&cp, cmdNoteCut, 0);
				}

				if (pat[row][j].volume <= 64)
				{
					vol = (pat[row][j].volume > 0x3f)?0xFF:(pat[row][j].volume<<2);
				}
				if (pat[row][j].instrument)
				{
					ins = pat[row][j].instrument - 1;
				}

				if (pat[row][j].command == 7) /* cmdPitchSlideToNote, so flag this note as a portamento-target instead of a note-on event */
				{
					nte |= 0x80;
				}

				if ((ins!=-1)||(nte!=-1)||(vol!=-1))
				{
					if ((cpmax - cp) < 4) goto channel_fill_failed;
					uint8_t *act=cp;
					*cp++=cmdPlayNote;
					if (ins!=-1)
					{
						*act|=cmdPlayIns;
						*cp++=ins;
					}
					if (nte!=-1)
					{
						*act|=cmdPlayNte;
						*cp++=nte;
					}
					if (vol!=-1)
					{
						*act|=cmdPlayVol;
						*cp++=vol;
					}
				}

				switch (pat[row][j].command)
				{
					case 0: /* . */
					case 1: /* A - Speed, global */
					case 2: /* B - Position Jump, global */
					case 3: /* C - Pattern Break, global */
						break;
					case 4: /* D - VolumeSlide */
						if (pat[row][j].parameters & 0x0f)
						{
							putcmd(&cp, cmdVolSlideDown, (pat[row][j].parameters&0x0f)<<2);
						} else {
							putcmd(&cp, cmdVolSlideUp, (pat[row][j].parameters>>4)<<2);
						}
						break;
					case 5: /* E - PortamentoDown */
						putcmd(&cp, cmdRowPitchSlideDown, pat[row][j].parameters);
						break;
					case 6: /* F - PortamentoUp */
						putcmd(&cp, cmdRowPitchSlideUp, pat[row][j].parameters);
						break;
					case 7: /* G - TonePortamento */
						putcmd(&cp, cmdPitchSlideToNote, pat[row][j].parameters);
						break;
					case 8: /* H - Vibrato */
						putcmd(&cp, cmdPitchVibrato, pat[row][j].parameters);
						break;
					case 9: /* I - Tremor */
						putcmd(&cp, cmdTremor, pat[row][j].parameters);
						break;
					case 10: /* J - Arpeggio, not implemented in Scream Tracker 2 */
					case 11: /* K - Vibra, VolumeSlide, not implemented in Scream Tracker 2 */
					case 12: /* L - */
					case 13: /* M - */
					case 14: /* N - */
					case 15: /* O - Tone, VolumeSlide, not implemented in Scream Tracker 2*/
						break;
				}

				if (cp!=(tp+2))
				{
					if (0)
					{
channel_fill_failed:
						cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] warning: Pattern %d, row %d contains artificially excessive amounts of entries\n", t, row);
					}

					tp[0]=row;
					tp[1]=cp-tp-2;
					tp=cp;
					cp=tp+2;
					cpmax=cp+255;
				}
			}

			trk=&m->tracks[t*(m->channum+1)+j];
			len=tp-temptrack;

			if (!len)
			{
				trk->ptr=trk->end=0;
			} else {
				trk->ptr=malloc(sizeof(uint8_t)*len);
				trk->end=trk->ptr+len;
				if (!trk->ptr)
				{
					free (temptrack);
					cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Out of mem #3\n");
					return errAllocMem;
				}
				memcpy(trk->ptr, temptrack, len);
			}
		}
#undef putcmd

#define putcmd(a,b,c)	do { if (putcmd (a,b,c, cpmax)) goto global_fill_failed; } while(0)

		do {
			uint8_t *cp, *cpmax, *tp;
			struct gmdtrack *trk;
			uint16_t len;

			tp=temptrack;
			cp=tp+2;
			cpmax=cp+255;

			if (t==orders[0])
			{
				int p = hdr.tempo;

				if (hdr.min < 21)
				{
					p = ((p/10)<<4) | (p % 10);
				}

				if (!p)
				{
					p = 0x60;
				}

				putcmd(&cp, cmdTempo, p>>4);

				putcmd(&cp, cmdSpeed, tempo_table[p] / 10);
				putcmd(&cp, cmdFineSpeed, tempo_table[p]%10);

				if (hdr.gv!=0x40)
				{
					putcmd(&cp, cmdGlobVol, hdr.gv<<2);
				}
			}

			for (row=0; row < 64; row++)
			{
				for (j=0; j<m->channum; j++)
				{
					switch (pat[row][j].command)
					{
						case 0: /* . */
							break;
						case 1: /* A - Speed, global */
							{
								int p = pat[row][j].parameters;
								if (hdr.min < 21)
								{
									p = ((p/10)<<4) | (p % 10);
								}

								if (p)
								{
									putcmd(&cp, cmdTempo, p>>4);

									putcmd(&cp, cmdSpeed, tempo_table[p] / 10);
									putcmd(&cp, cmdFineSpeed, tempo_table[p]%10);
								}
							}
							break;
						case 2: /* B - Position Jump, global */
							putcmd(&cp, cmdGoto, pat[row][j].parameters);
							break;
						case 3: /* C - Pattern Break, global */
							putcmd(&cp, cmdBreak, pat[row][j].parameters);
							break;
						case 4: /* D - VolumeSlide */
						case 5: /* E - PortamentoDown */
						case 6: /* F - PortamentoUp */
						case 7: /* G - TonePortamento */
						case 8: /* H - Vibrato */
						case 9: /* I - Tremor */
						case 10: /* J - Arpeggio, not implemented in Scream Tracker 2 */
						case 11: /* K - Vibra, VolumeSlide, not implemented in Scream Tracker 2 */
						case 12: /* L - */
						case 13: /* M - */
						case 14: /* N - */
						case 15: /* O - Tone, VolumeSlide, not implemented in Scream Tracker 2*/
							break;
					}
				}

				if (cp!=(tp+2))
				{
					if (0)
					{
global_fill_failed:
						cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] warning: Pattern %d, row %d contains artificially excessive amounts of global commands\n", t, row);
					}

					tp[0]=row;
					tp[1]=cp-tp-2;
					tp=cp;
					cp=tp+2;
					cpmax=cp+255;
				}
			}

#undef putcmd
			trk=&m->tracks[t*(m->channum+1)+m->channum];
			len=tp-temptrack;

			if (!len)
			{
				trk->ptr=trk->end=0;
			} else {
				trk->ptr=malloc(sizeof(uint8_t)*len);
				trk->end=trk->ptr+len;
				if (!trk->ptr)
				{
					free (temptrack);
					cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Out of mem #4\n");
					return errAllocMem;
				}
				memcpy(trk->ptr, temptrack, len);
			}
		} while (0);
	}

	free (temptrack);
	temptrack = 0;

	for (i=0; i<m->instnum; i++)
	{
		struct gmdsample *sp=&m->modsamples[i];
		struct sampleinfo *sip=&m->samples[i];
		int l;
		if (sp->handle==0xFFFF)
			continue;

		l=sip->length;
#ifdef STM_LOAD_DEBUG
		cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Instrument %u/%u sample, seeking to 0x%08x\n", i+1, m->instnum, smppara[i]);
#endif
		file->seek_set (file, smppara[i]);

		sip->ptr=malloc(sizeof(int8_t)*(l+16));
		if (!sip->ptr)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] Out of mem #5\n");
			return errAllocMem;
		}
		if (file->read (file, sip->ptr, l) != l)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[GMD/STM] warning, read failed #8\n");
		}
	}

	return errOk;
}
