/* OpenCP Module Player
 * copyright (c) 1994-'10 Niklas Beisert <nbeisert@physik.tu-muenchen.de>
 * copyright (c) 2004-'26 Stian Skjelstad <stian.skjelstad@gmail.com>
 *
 * XMPlay .MXM module loader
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
 *
 * revision history: (please note changes here)
 *  -kb980717   Tammo Hinrichs <opencp@gmx.net>
 *    -EXPERIMENTAL STAGE - i need MANY .MXMs to test! :)
 *    -loops don't seem to be correct sometimes, don't know why
 */

#include "config.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "cpiface/cpiface.h"
#include "dev/mcp.h"
#include "filesel/filesystem.h"
#include "stuff/err.h"
#include "xmplay.h"

struct LoadMXMResources
{
	struct sampleinfo **smps;
	struct xmpsample **msmps;
	unsigned int *instsmpnum;
};


static void FreeResources(struct LoadMXMResources *r, struct xmodule *m)
{
	int i;

	if (r->smps||r->msmps)
		for (i=0; i<m->ninst; i++)
		{
			if (r->smps)
				if (r->smps[i])
					free(r->smps[i]);
			if (r->msmps)
				if (r->msmps[i])
				free(r->msmps[i]);
		}
	if (r->smps)
	{
		free(r->smps);
		r->smps = 0;
	}
	if (r->msmps)
	{
		free(r->msmps);
		r->msmps = 0;
	}
	if (r->instsmpnum)
	{
		free(r->instsmpnum);
		r->instsmpnum = 0;
	}
}

OCP_INTERNAL int xmpLoadMXM (struct cpifaceSessionAPI_t *cpifaceSession, struct xmodule *m, struct ocpfilehandle_t *file)
{
	uint8_t deltasamps/*, modpanning*/;

	struct __attribute__((packed))
	{
		uint8_t sig[4];
		uint32_t ordnum;
		uint32_t restart;
		uint32_t channum;
		uint32_t patnum;
		uint32_t insnum;
		uint8_t tempo;
		uint8_t speed;
		uint16_t opt;
		uint32_t sampstart;
		uint32_t samples8;
		uint32_t samples16;
		int32_t lowpitch;
		int32_t highpitch;
		uint8_t panpos[32];
		uint8_t ord[256];
		uint32_t insofs[128];
		uint32_t patofs[256];
	} mxmhead;

	unsigned int i,j;

	uint32_t guspos[128*16];
	struct LoadMXMResources r;

	r.smps = 0;
	r.msmps = 0;
	r.instsmpnum = 0;

	m->envelopes=0;
	m->samples=0;
	m->instruments=0;
	m->sampleinfos=0;
	m->patlens=0;
	m->patterns=0;
	m->orders=0;
	m->ismod=0;
	m->ft2_e60bug=1;

	/* 1st: read headers */

	if (file->read (file, &mxmhead, sizeof(mxmhead)) != sizeof(mxmhead))
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] read() header failed\n");
		return errFileRead;
	}
	if (memcmp(&mxmhead.sig, "MXM\0", 4))
		return errFormStruc;

	mxmhead.ordnum    = uint32_little (mxmhead.ordnum);
	mxmhead.restart   = uint32_little (mxmhead.restart);
	mxmhead.channum   = uint32_little (mxmhead.channum);
	mxmhead.patnum    = uint32_little (mxmhead.patnum);
	mxmhead.insnum    = uint32_little (mxmhead.insnum);
	mxmhead.opt       = uint16_little (mxmhead.opt);
	mxmhead.sampstart = uint32_little (mxmhead.sampstart);
	mxmhead.samples8  = uint32_little (mxmhead.samples8);
	mxmhead.samples16 = uint32_little (mxmhead.samples16);
	mxmhead.lowpitch  = int32_little (mxmhead.lowpitch);
	mxmhead.highpitch = int32_little (mxmhead.highpitch);

	if (!mxmhead.ordnum)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] no orders\n");
		return errFormMiss;
	}

	if (!mxmhead.ordnum)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] no orders\n");
		return errFormMiss;
	}

	if (mxmhead.ordnum > 256)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] too many orders\n");
		return errFormMiss;
	}

	if (!mxmhead.channum)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] no channels\n");
		return errFormMiss;
	}

	if (mxmhead.channum > 32)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] too many channels\n");
		return errFormMiss;
	}

	if (mxmhead.patnum > 255)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] too many patterns\n");
		return errFormMiss;
	}

	if (!mxmhead.insnum)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] no instruments\n");
		return errFormMiss;
	}

	if (mxmhead.insnum > 128)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] too many instruments\n");
		return errFormMiss;
	}


	if (!(mxmhead.samples8 | mxmhead.samples16))
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] no sample data\n");
		return errFormStruc;
	}

	if (mxmhead.samples8 & 0x0f)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] number of 8-bit samples is not 16 byte aligned\n");
		return errFormStruc;
	}

	if (mxmhead.samples16 & 0x07)
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] number of 16-bit samples is not 16 byte aligned\n");
		return errFormStruc;
	}

	if ((mxmhead.samples8 > 1024*1024) || (mxmhead.samples16 > 512*1024) || ((mxmhead.samples8 + mxmhead.samples16*2) > (1024 * 1024)))
	{
		cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] more than 1M of samples requested\n");
		return errFormStruc;
	}

	for (i=0;i<128;i++)
		mxmhead.insofs[i] = uint32_little (mxmhead.insofs[i]);
	for (i=0;i<256;i++)
		mxmhead.patofs[i] = uint32_little (mxmhead.patofs[i]);

	snprintf (m->name, sizeof (m->name), "MXMPlay module");

	/* TODO? modpanning = !!(mxmhead.opt&2);*/
	deltasamps = !!(mxmhead.opt&4);

	m->linearfreq=!!(mxmhead.opt&1);
	m->nchan=mxmhead.channum;

	m->ninst=mxmhead.insnum;
	m->nenv=2*mxmhead.insnum;

	m->npat=mxmhead.patnum+1;

	m->nord=mxmhead.ordnum;
	m->loopord=mxmhead.restart;

	m->inibpm=mxmhead.speed;
	m->initempo=mxmhead.tempo;

	m->orders=malloc(sizeof(uint16_t)*m->nord);

	m->patterns=(uint8_t (**)[5])calloc(sizeof(void *), m->npat);
	m->patlens=malloc(sizeof(uint16_t)*m->npat);

	m->instruments=calloc(sizeof(struct xmpinstrument), m->ninst);
	m->envelopes=calloc(sizeof(struct xmpenvelope), m->nenv);

	r.smps = calloc(sizeof(struct sampleinfo *),m->ninst);
	r.msmps = calloc(sizeof(struct xmpsample *),m->ninst);
	r.instsmpnum = malloc(sizeof(int)*m->ninst);

	if (!r.smps||!r.msmps||!r.instsmpnum||!m->instruments||!m->envelopes||!m->patterns||!m->orders||!m->patlens)
	{
		FreeResources (&r, m);
		return errAllocMem;
	}

	for (i=0; i<32; i++)
		m->panpos[i]=0x11*mxmhead.panpos[i];

	for (i=0; i<m->nord; i++)
		m->orders[i]=(mxmhead.ord[i]<mxmhead.patnum)?mxmhead.ord[i]:mxmhead.patnum;

	m->patlens[mxmhead.patnum]=64;
	m->patterns[mxmhead.patnum]= calloc(sizeof(uint8_t)*64,mxmhead.channum*5);
	if (!m->patterns[mxmhead.patnum])
	{
		FreeResources (&r, m);
		return errAllocMem;
	}

	/* 2nd: read instruments */

	memset(guspos,0xff,sizeof (guspos));

	m->nsampi=0;
	m->nsamp=0;

	for (i=0; i<m->ninst; i++)
	{
		struct xmpinstrument *ip=&m->instruments[i];
		struct xmpenvelope *env=m->envelopes+2*i;

		struct __attribute__((packed))
		{
			uint32_t sampnum;
			uint8_t snum[96];
			uint16_t volfade;
			uint8_t vibtype, vibsweep, vibdepth, vibrate;
			uint8_t vnum, vsustain, vloops, vloope;
			uint16_t venv[12][2];
			uint8_t pnum, psustain, ploops, ploope;
			uint16_t penv[12][2];
			uint8_t res[46];
		} mxmins;
		uint16_t volfade;
		long el=0;
		int16_t k, h;
		int p;

		file->seek_set (file, mxmhead.insofs[i]);

		/*
		r.smps[i]=0;
		r.msmps[i]=0;
		*/

		memset (&mxmins, 0, sizeof (mxmins));
		if (file->read (file, &mxmins, sizeof(mxmins)) != sizeof(mxmins))
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #1\n");
		}
		mxmins.sampnum = uint32_little (mxmins.sampnum);
		mxmins.volfade = uint16_little (mxmins.volfade);

		if (!mxmins.sampnum)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] error, no samples for instrument %d\n", i + 1);
			FreeResources (&r, m);
			return errFormMiss;
		}
		if (mxmins.sampnum > 16)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] error, too many samples %d for instrument %d\n", mxmins.sampnum, i + 1);
			FreeResources (&r, m);
			return errFormStruc;
		}

		/* venv[] and penv[] hold 12 points, the XM loader truncates the same way */
		if (mxmins.vnum>12)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, Number of volume points %d > 12, truncating\n", mxmins.vnum);
			mxmins.vnum=12;
		}
		if (mxmins.pnum>12)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, Number of panning points %d > 12, truncating\n", mxmins.pnum);
			mxmins.pnum=12;
		}
		for (k=0;k<12;k++)
			for (h=0;h<2;h++)
			{
				mxmins.venv[k][h] = uint16_little (mxmins.venv[k][h]);
				mxmins.penv[k][h] = uint16_little (mxmins.penv[k][h]);
			}
		snprintf (ip->name, sizeof (ip->name), "instrument %02d", i + 1);

		memset(ip->samples, 0xff, 2*128);
		r.instsmpnum[i]=mxmins.sampnum;

		r.smps[i]=calloc(sizeof(struct sampleinfo), mxmins.sampnum);
		r.msmps[i]=calloc(sizeof(struct xmpsample), mxmins.sampnum);

		if (!r.smps[i]||!r.msmps[i])
		{
			FreeResources (&r, m);
			return errAllocMem;
		}

		for (j=0; j<96; j++)
			if (mxmins.snum[j]<mxmins.sampnum)
				ip->samples[j]=m->nsamp+mxmins.snum[j];

		volfade = mxmins.volfade;

		env[0].speed=0;
		env[0].type=0;
		for (j=0; j<mxmins.vnum; j++)
			el+=mxmins.venv[j][0]; /* Sum up all the lengths */
		if (el >= UINT16_MAX)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] Total volume envelope length %lu for instrument %d exceeds %"PRIu16", so unable to create curve\n", el, i + 1, UINT16_MAX);
			FreeResources (&r, m);
			return errFormStruc;
		}
		env[0].env=malloc(sizeof(uint8_t)*(el+1)); /* Create one continues curve */
		if (!env[0].env)
		{
			FreeResources (&r, m);
			return errAllocMem;
		}
		p=0;
		h=mxmins.venv[0][1]*4; /* initial value */
		for (j=0; j<mxmins.vnum; j++)
		{
			int16_t l=mxmins.venv[j][0]; /* current length */
			int16_t dh=mxmins.venv[j+1][1]*4-h;
			for (k=0; k<l; k++)
			{
				int16_t cv=h+dh*k/l;
				env[0].env[p++]=(cv>255)?255:cv;
			}
			h+=dh;
		}

		env[0].len=p;
		env[0].env[p]=(h>255)?255:h;
		if (mxmins.vsustain<0xff)
		{
			env[0].type|=xmpEnvSLoop;
			env[0].sustain=0;
			for (j=0; j<mxmins.vsustain; j++)
				env[0].sustain+=mxmins.venv[j][0];
		}
		if (mxmins.vloope<0xff)
		{
			env[0].type|=xmpEnvLoop;
			env[0].loops=env[0].loope=0;
			for (j=0; j<mxmins.vloops; j++)
				env[0].loops+=mxmins.venv[j][0];
			for (j=0; j<mxmins.vloope; j++)
				env[0].loope+=mxmins.venv[j][0];
		}

		env[1].speed=0;
		env[1].type=0;
		el=0;
		for (j=0; j<mxmins.pnum; j++)
			el+=mxmins.penv[j][0];
		if (el >= UINT16_MAX)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] Total volume envelope length %lu for instrument %d exceeds %"PRIu16", so unable to create curve\n", el, i + 1, UINT16_MAX);
			FreeResources (&r, m);
			return errFormStruc;
		}
		env[1].env=malloc(sizeof(uint8_t)*(el+1));
		if (!env[1].env)
		{
			FreeResources (&r, m);
			return errAllocMem;
		}
		p=0;
		h=mxmins.penv[0][1]*4;
		for (j=0; j<mxmins.pnum; j++)
		{
			int16_t l=mxmins.penv[j][0];
			int16_t dh=mxmins.penv[j+1][1]*4-h;
			for (k=0; k<l; k++)
			{
				int16_t cv=h+dh*k/l;
				env[1].env[p++]=(cv>255)?255:cv;
			}
			h+=dh;
		}

		env[1].len=p;
		env[1].env[p]=(h>255)?255:h;
		if (mxmins.psustain<0xff)
		{
			env[1].type|=xmpEnvSLoop;
			env[1].sustain=0;
			for (j=0; j<mxmins.psustain; j++)
				env[1].sustain+=mxmins.penv[j][0];
		}
		if (mxmins.ploope<0xff)
		{
			env[1].type|=xmpEnvLoop;
			env[1].loops=env[1].loope=0;
			for (j=0; j<mxmins.ploops; j++)
				env[1].loops+=mxmins.penv[j][0];
			for (j=0; j<mxmins.ploope; j++)
				env[1].loope+=mxmins.penv[j][0];
		}


		for (j=0; j<mxmins.sampnum; j++)
		{
			struct __attribute__((packed))
			{
				uint8_t sampstart[3];
				uint8_t gusloopstart[3];
				uint8_t gusloopend[3];
				uint8_t gusmode;
				uint8_t vol;
				uint8_t pan;
				uint16_t relpitch;
				uint8_t res[2];
			} mxmsamp;
			uint8_t bit16, sloop, sbidi;
			struct xmpsample *sp=&r.msmps[i][j];
			struct sampleinfo *sip=&r.smps[i][j];
			uint32_t sampstart, gusloopstart, gusloopend;

			uint32_t l;

			memset (&mxmsamp, 0, sizeof (mxmsamp));
			if (file->read (file, &mxmsamp, sizeof(mxmsamp)) != sizeof(mxmsamp))
			{
				cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #2\n");
			}

			sampstart = mxmsamp.sampstart[0] | ((uint32_t)(mxmsamp.sampstart[1])<<8) | ((uint32_t)(mxmsamp.sampstart[2])<<16);
			gusloopstart = mxmsamp.gusloopstart[0] | ((uint32_t)(mxmsamp.gusloopstart[1])<<8) | ((uint32_t)(mxmsamp.gusloopstart[2])<<16);
			gusloopend = mxmsamp.gusloopend[0] | ((uint32_t)(mxmsamp.gusloopend[1])<<8) | ((uint32_t)(mxmsamp.gusloopend[2])<<16);

			mxmsamp.relpitch = uint16_little (mxmsamp.relpitch);

			bit16=!!(mxmsamp.gusmode&0x04);
			sloop=!!(mxmsamp.gusmode&0x08);
			sbidi=!!(mxmsamp.gusmode&0x18);

#if 0
			if (bit16)
			{ /* unquirk GUS 16-bit DMA */
				sampstart    = ((sampstart    & 0xc0000) >> 1) | (sampstart    & 0x1ffff);
				gusloopstart = ((gusloopstart & 0xc0000) >> 1) | (gusloopstart & 0x1ffff);
				gusloopend   = ((gusloopend   & 0xc0000) >> 1) | (gusloopend   & 0x1ffff);
			}
#endif

			snprintf (sp->name, sizeof (sp->name), "sample %02d", m->nsampi+1);
			sp->name[22]=0;
			sp->handle=0xFFFF;
			sp->normnote=-mxmsamp.relpitch;
			sp->normtrans=-((mxmsamp.relpitch & 0xff00) + ((mxmsamp.relpitch&0xff)?0x100:0));
			sp->stdvol=(mxmsamp.vol>0x3F)?0xFF:(mxmsamp.vol<<2);
			sp->stdpan=mxmsamp.pan;
			sp->opt=0;
			sp->volfade=volfade;
			sp->vibtype=(mxmins.vibtype==1)?3:(mxmins.vibtype==2)?1:(mxmins.vibtype==3)?2:0;
			sp->vibdepth=mxmins.vibdepth<<2;
			sp->vibspeed=0;
			sp->vibrate=mxmins.vibrate<<8;
			sp->vibsweep=0xFFFF/(mxmins.vibsweep+1);
			sp->volenv=env[0].env?(2*i+0):0xFFFF;
			sp->panenv=env[1].env?(2*i+1):0xFFFF;
			sp->pchenv=0xFFFF;

			guspos[m->nsampi] = sampstart;
			if (gusloopstart < sampstart)
			{
				gusloopstart = sampstart;
			}
			if (gusloopend < sampstart)
			{
				gusloopend = sampstart;
			}
			gusloopstart -= sampstart;
			gusloopend -= sampstart;
/*
			if (bit16)
			{
				gusloopstart>>=1;
				gusloopend>>=1;
			}
*/
			sip->length=gusloopend;
			sip->loopstart=gusloopstart;
			sip->loopend=gusloopend+1;
			sip->samprate=8363;
			sip->type=(bit16?mcpSamp16Bit:0)|(sloop?mcpSampLoop:0)|(sbidi?mcpSampBiDi:0);

			l=sip->length<<(!!(sip->type&mcpSamp16Bit));
			if (!l)
				continue;
			sip->ptr=malloc(sizeof(uint8_t)*(l+528));
			if (!sip->ptr)
			{
				FreeResources (&r, m);
				return errAllocMem;
			}
			sp->handle=m->nsampi++;
		}

		m->nsamp+=mxmins.sampnum;
	}

	m->samples=malloc(sizeof(struct xmpsample)*m->nsamp);
	m->sampleinfos=malloc(sizeof(struct sampleinfo)*m->nsampi);

	if (!m->samples||!m->sampleinfos)
	{
		FreeResources (&r, m);
		return errAllocMem;
	}

	m->nsampi=0;
	m->nsamp=0;
	for (i=0; i<m->ninst; i++)
	{
		for (j=0; j<r.instsmpnum[i]; j++)
		{
			m->samples[m->nsamp++]=r.msmps[i][j];
			if (r.smps[i][j].ptr)
				m->sampleinfos[m->nsampi++]=r.smps[i][j];
		}
		free(r.smps[i]);
		free(r.msmps[i]);
	}
	free(r.smps);
	free(r.msmps);
	free(r.instsmpnum);
	r.smps=0;
	r.msmps=0;
	r.instsmpnum=0;

	for (i=0; i<mxmhead.patnum; i++)
	{
		uint32_t patrows;
		uint8_t  pack;
		uint8_t pd[2];

		file->seek_set (file, mxmhead.patofs[i]);

		if (ocpfilehandle_read_uint32_le (file, &patrows))
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] error, read failed #3\n");
			return errFormMiss;
		}

		if (!patrows)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] no pattern rows\n");
			return errFormMiss;
		}
		m->patlens[i]=patrows;
		m->patterns[i]=malloc(sizeof(uint8_t)*patrows*mxmhead.channum*5);
		if (!m->patterns[i])
			return errAllocMem;

		memset(m->patterns[i], 0, patrows*mxmhead.channum*5);

		for (j=0; j<patrows; j++)
		{
			uint8_t *currow=(uint8_t *)(m->patterns[i])+j*mxmhead.channum*5;
			if (ocpfilehandle_read_uint8 (file, &pack))
			{
				cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #4\n");
			}
			while (pack)
			{
				uint8_t *cur=currow+5*(pack&0x1f);
				if (pack&0x20)
				{
					if (file->read (file, pd, 2) != 2)
					{
						cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #5\n");
					}
					cur[0]=pd[0];
					cur[1]=pd[1];
				}
				if (pack&0x40)
				{
					if (file->read (file, pd, 1) != 1)
					{
						cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #6\n");
					}
					cur[2]=pd[0];
				}
				if (pack&0x80)
				{
					if (file->read (file, pd, 2) != 2)
						cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #7\n");
					cur[3]=pd[0];
					cur[4]=pd[1];
				}
				if (ocpfilehandle_read_uint8 (file, &pack))
				{
					cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #8\n");
				}
			}
		}
	}

	{
		uint32_t gsize=mxmhead.samples8+2*mxmhead.samples16;
		int8_t *gusmem = malloc(sizeof(int8_t)*gsize);
		//int16_t *gus16 = (int16_t *)(gusmem+mxmhead.samples8);
		file->seek_set (file, mxmhead.sampstart);
		int res;
		if ((res = file->read (file, gusmem, gsize)) != gsize)
		{
			cpifaceSession->cpiDebug (cpifaceSession, "[XM/MXM] warning, read failed #9\n");
			memset (gusmem + res, 0, gsize - res);
		}

		if (deltasamps)
		{
			int8_t db=0;
			for (i=0; i<mxmhead.samples8; i++)
			{
				gusmem[i] = db += gusmem[i];
			}

			int16_t *gus16 = (int16_t *)(gusmem+mxmhead.samples8);
			int16_t dw=0;
			for (i=0; i<mxmhead.samples16; i++)
			{
				gus16[i]=dw+=gus16[i];
			}
		}

		for (i=0; i<m->nsampi; i++)
		{
			uint32_t actpos=guspos[i];
			uint32_t len=m->sampleinfos[i].length;
			if (m->sampleinfos[i].type&mcpSamp16Bit)
			{
				len<<=1;

				/* unquirk GUS 16-bit DMA */
				actpos<<=1;
				uint32_t poslo=actpos&0x03FFFE;
				uint32_t poshi=actpos&0x180000;
				actpos=poslo|(poshi>>1);
			}
			if (actpos > gsize)
			{	/* should not be reachable */
				cpifaceSession->cpiDebug (cpifaceSession, "sample #%d has sample that starts outside GUS memorywindow, chopping\n", i);
				memset (m->sampleinfos[i].ptr, 0, len);
			} else {
				if ((len+actpos)>gsize)
				{ /* should not be reachable */
					memset (m->sampleinfos[i].ptr, 0, len);
					cpifaceSession->cpiDebug (cpifaceSession, "sample #%d has sample that goes outside GUS memorywindow, chopping\n", i);
					len = gsize-actpos;
				}
				memcpy(m->sampleinfos[i].ptr, gusmem+actpos, len);
			}
		}

		free(gusmem);
	}
	return errOk;
}
