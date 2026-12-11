/* See SetBfreeHost.h. */
#include "SetBfreeHost.h"

#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

#include "cfgParser.h"
#include "midi.h"
#include "overdrive.h"
#include "tonegen.h"
#include "vibrato.h"
#include "whirl.h"

double SampleRateD = 48000.0;

void tobSetSampleRate (double rate) { SampleRateD = rate; }

/* ---- named controls ---------------------------------------------------- */

#define TOB_MAX_CONTROLS 160

typedef struct
{
	const char* name; /* string literals of the engine */
	void (*function) (void*, unsigned char);
	void* data;
} TobControl;

typedef struct
{
	TobControl controls[TOB_MAX_CONTROLS];
	int        count;
} TobControls;

void* tobAllocControls (void) { return calloc (1, sizeof (TobControls)); }
void tobFreeControls (void* controls) { free (controls); }

void useMIDIControlFunction (void* m, const char* cfname, void (*f) (void*, unsigned char), void* d)
{
	TobControls* table = (TobControls*)m;
	if (table == NULL || table->count >= TOB_MAX_CONTROLS)
		return;
	table->controls[table->count].name     = cfname;
	table->controls[table->count].function = f;
	table->controls[table->count].data     = d;
	++table->count;
}

int tobSetControl (void* controls, const char* name, int value)
{
	TobControls* table = (TobControls*)controls;
	int          i;
	if (table == NULL)
		return 0;
	for (i = 0; i < table->count; ++i)
		if (strcmp (table->controls[i].name, name) == 0) {
			table->controls[i].function (table->controls[i].data, (unsigned char)(value < 0 ? 0 : value > 127 ? 127 : value));
			return 1;
		}
	return 0;
}

void callMIDIControlFunction (void* m, const char* cfname, unsigned char val) { tobSetControl (m, cfname, val); }

/* The engine reports changes it made itself (to move the controls of a GUI): nothing to do here. */
void notifyControlChangeByName (void* mcfg, const char* cfname, unsigned char val) { (void)mcfg; (void)cfname; (void)val; }
void notifyControlChangeById (void* mcfg, int id, unsigned char val) { (void)mcfg; (void)id; (void)val; }

/* ---- configuration ----------------------------------------------------- */

int tobConfigure (void* tonegen, void* whirl, void* preamp, const char* key, const char* value)
{
	ConfigContext context;
	int           taken = 0;
	context.fname  = "JamFoundry";
	context.linenr = 0;
	context.name   = key;
	context.value  = value;
	if (tonegen != NULL) {
		taken += oscConfig ((struct b_tonegen*)tonegen, &context);
		taken += scannerConfig ((struct b_tonegen*)tonegen, &context);
	}
	if (whirl != NULL)
		taken += whirlConfig ((struct b_whirl*)whirl, &context);
	if (preamp != NULL)
		taken += ampConfig (preamp, &context);
	return taken;
}

void showConfigfileContext (ConfigContext* cfg, const char* msg) { (void)cfg; (void)msg; }
void configIntUnparsable (ConfigContext* cfg) { (void)cfg; }
void configIntOutOfRange (ConfigContext* cfg, int min, int max) { (void)cfg; (void)min; (void)max; }
void configDoubleUnparsable (ConfigContext* cfg) { (void)cfg; }
const char* getConfigValue (ConfigContext* cfg) { return cfg->value; }

static int parseInt (const char* text, int* value)
{
	char* end = NULL;
	long  parsed = strtol (text, &end, 10);
	if (end == text)
		return 0;
	*value = (int)parsed;
	return 1;
}

static int parseDouble (const char* text, double* value)
{
	/* Values are written with a decimal point, whatever the locale: parse by hand. */
	double      result = 0.0, scale = 1.0;
	int         negative = 0, digits = 0;
	const char* p = text;
	while (*p == ' ' || *p == '\t')
		++p;
	if (*p == '-' || *p == '+')
		negative = *p++ == '-';
	for (; *p >= '0' && *p <= '9'; ++p, ++digits)
		result = result * 10.0 + (*p - '0');
	if (*p == '.')
		for (++p; *p >= '0' && *p <= '9'; ++p, ++digits) {
			scale *= 0.1;
			result += (*p - '0') * scale;
		}
	if (digits == 0)
		return 0;
	*value = negative ? -result : result;
	return 1;
}

void setConfigInt (int* vp, ConfigContext* cfg) { parseInt (cfg->value, vp); }
void setConfigRangeInt (int* vp, ConfigContext* cfg) { parseInt (cfg->value, vp); }
void setConfigDouble (double* vp, ConfigContext* cfg) { parseDouble (cfg->value, vp); }

int getConfigParameter_i (const char* par, ConfigContext* cfg, int* vp)
{
	if (strcasecmp (cfg->name, par) != 0)
		return 0;
	return parseInt (cfg->value, vp) ? 1 : -1;
}

int getConfigParameter_d (const char* par, ConfigContext* cfg, double* vp)
{
	if (strcasecmp (cfg->name, par) != 0)
		return 0;
	return parseDouble (cfg->value, vp) ? 1 : -1;
}

int getConfigParameter_f (const char* par, ConfigContext* cfg, float* vp)
{
	double value = 0.0;
	if (strcasecmp (cfg->name, par) != 0)
		return 0;
	if (! parseDouble (cfg->value, &value))
		return -1;
	*vp = (float)value;
	return 1;
}

int getConfigParameter_ir (const char* par, ConfigContext* cfg, int* vp, int lowInc, int highInc)
{
	int value = 0;
	if (strcasecmp (cfg->name, par) != 0)
		return 0;
	if (! parseInt (cfg->value, &value) || value < lowInc || value > highInc)
		return -1;
	*vp = value;
	return 1;
}

int getConfigParameter_dr (const char* par, ConfigContext* cfg, double* vp, double lowInc, double highInc)
{
	double value = 0.0;
	if (strcasecmp (cfg->name, par) != 0)
		return 0;
	if (! parseDouble (cfg->value, &value) || value < lowInc || value > highInc)
		return -1;
	*vp = value;
	return 1;
}

int getConfigParameter_fr (const char* par, ConfigContext* cfg, float* vp, float lowInc, float highInc)
{
	double value = 0.0;
	if (strcasecmp (cfg->name, par) != 0)
		return 0;
	if (! parseDouble (cfg->value, &value) || value < lowInc || value > highInc)
		return -1;
	*vp = (float)value;
	return 1;
}
