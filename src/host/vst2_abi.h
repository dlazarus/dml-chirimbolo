/* vst2.h — definiciones mínimas de la ABI VST 2.4 (x86_64), escritas a mano.
 *
 * Valores numéricos y disposición de campos VERIFICADOS contra los headers del
 * SDK de Steinberg (copia de referencia privada en work/ref/vst2-sdk/aeffect.h
 * y aeffectx.h; no se redistribuyen). Cómo se comprobó:
 *   - AEffectOpcodes (aeffect.h): enum implícito desde effOpen=0 → effSetChunk=24.
 *   - AEffectXOpcodes (aeffectx.h:350): `effProcessEvents = effSetChunk + 1` = 25.
 *   - AudioMasterOpcodesX (aeffectx.h:281):
 *       `audioMasterWantMidi = audioMasterPinConnected + 2` = 6  (¡no 5!)
 *   - Comprobación cruzada con valores conocidos: effGetVendorString=47,
 *     effCanDo=51, effGetTailSize=52, audioMasterGetTime=7,
 *     audioMasterGetSampleRate=16, audioMasterGetDirectory=40.
 *
 * Sólo contiene lo que necesita el host deMeasure; añade lo que haga falta.
 */
#ifndef APVST2_H
#define APVST2_H

#include <stdint.h>
#include <stddef.h>

#define VST_MAGIC      0x56737450   /* 'VstP' */
#define VST_HOST_VER   2400         /* decimos ser host VST 2.4 */

typedef int32_t  vst_i32;
typedef int64_t  vst_iptr;          /* VstIntPtr en plataforma de 64 bits */

struct AEffect;
typedef struct AEffect AEffect;

typedef vst_iptr (*dispatcher_proc)(struct AEffect *, vst_i32 op, vst_i32 index,
                                     vst_iptr value, void *ptr, float opt);
typedef void     (*process_proc)(struct AEffect *, float **in, float **out, vst_i32 frames);
typedef void     (*setparam_proc)(struct AEffect *, vst_i32 index, float value);
typedef float    (*getparam_proc)(struct AEffect *, vst_i32 index);
typedef vst_iptr (*audio_master_cb)(struct AEffect *, vst_i32 op, vst_i32 index,
                                    vst_iptr value, void *ptr, float opt);

/* #pragma pack(8) en el SDK; en x86_64 la alineación natural coincide. */
struct AEffect {
    vst_i32         magic;              /* 'VstP' */
    dispatcher_proc dispatcher;
    process_proc    process_deprecated; /* VST1, no usar */
    setparam_proc   setParameter;
    getparam_proc   getParameter;
    vst_i32         numPrograms;
    vst_i32         numParams;
    vst_i32         numInputs;
    vst_i32         numOutputs;
    vst_i32         flags;
    vst_iptr        resvd1, resvd2;     /* host debe dejarlos a 0 */
    vst_i32         initialDelay;       /* latencia en muestras */
    vst_i32         realQualities;      /* obsoleto */
    vst_i32         offQualities;       /* obsoleto */
    float           ioRatio;            /* obsoleto */
    void           *object;             /* puntero AudioEffect (C++) */
    void           *user;
    vst_i32         uniqueID;
    vst_i32         version;
    process_proc    processReplacing;
    process_proc    processDoubleReplacing; /* void(double**,double**,int32) */
    char            future[56];
};

/* flags */
enum {
    fHasEditor       = 1 << 0,
    fHasClip         = 1 << 1,
    fHasVu           = 1 << 2,
    fCanMono         = 1 << 3,
    fCanReplacing    = 1 << 4,
    fProgramChunks   = 1 << 5,
    fIsSynth         = 1 << 8,
    fNoSoundInStop   = 1 << 9,
    fExtIsAsync      = 1 << 10,
    fExtHasBuffer    = 1 << 11,
    fCanDoubleReplace= 1 << 12
};

/* host -> plugin */
enum {
    opOpen = 0, opClose,                    /* 0,1 */
    opSetProgram, opGetProgram,             /* 2,3 */
    opSetProgramName, opGetProgramName,     /* 4,5 */
    opGetParamLabel, opGetParamDisplay, opGetParamName, /* 6,7,8 */
    opGetVu,                                /* 9  (obsoleto) */
    opSetSampleRate, opSetBlockSize,        /* 10,11 */
    opMainsChanged,                         /* 12 */
    opEditGetRect, opEditOpen, opEditClose, /* 13,14,15 */
    opEditDraw, opEditMouse, opEditKey,     /* 16,17,18 obsoletos */
    opEditIdle,                             /* 19 */
    opEditTop, opEditSleep, opIdentify,     /* 20,21,22 obsoletos */
    opGetChunk, opSetChunk,                 /* 23,24 */
    /* extensión 2.x (aeffectx.h, empieza en effSetChunk+1) */
    opProcessEvents = 25,                   /* 25 */
    opCanBeAutomated, opString2Parameter,   /* 26,27 */
    opGetNumProgramCategories,              /* 28 */
    opGetProgramNameIndexed,                /* 29 */
    opCopyProgram, opConnectInput, opConnectOutput,   /* 30,31,32 */
    opGetInputProperties, opGetOutputProperties,      /* 33,34 */
    opGetPlugCategory,                      /* 35 */
    opGetCurrentPosition, opGetDestinationBuffer,     /* 36,37 */
    opOfflineNotify, opOfflinePrepare, opOfflineRun,  /* 38,39,40 */
    opProcessVarIo, opSetSpeakerArrangement,          /* 41,42 */
    opSetBlockSizeAndSampleRate,            /* 43 */
    opSetBypass,                            /* 44 */
    opGetEffectName,                        /* 45 */
    opGetErrorText,                         /* 46 */
    opGetVendorString, opGetProductString, opGetVendorVersion, /* 47,48,49 */
    opVendorSpecific,                       /* 50 */
    opCanDo,                                /* 51 */
    opGetTailSize,                          /* 52 */
    opIdle, opGetIcon, opSetViewPosition,   /* 53,54,55 */
    opGetParameterProperties,               /* 56 */
    opKeysRequired, opGetVstVersion,        /* 57,58 */
    opEditKeyDown, opEditKeyUp, opSetEditKnobMode,    /* 59,60,61 */
    opGetMidiProgramName, opGetCurrentMidiProgram, opGetMidiProgramCategory,
    opHasMidiProgramsChanged, opGetMidiKeyName,       /* 62..66 */
    opBeginSetProgram, opEndSetProgram,     /* 67,68 */
    opGetSpeakerArrangement, opShellGetNextPlugin,    /* 69,70 */
    opStartProcess, opStopProcess,          /* 71,72 */
    opSetTotalSampleToProcess, opSetPanLaw, /* 73,74 */
    opBeginLoadBank, opBeginLoadProgram,    /* 75,76 */
    opSetProcessPrecision,                  /* 77 */
    opGetNumMidiInputChannels, opGetNumMidiOutputChannels /* 78,79 */
};

/* plugin -> host */
enum {
    msAutomate = 0, msVersion, msCurrentId, msIdle, msPinConnected, /* 0..4 */
    msWantMidi = 6, msGetTime, msProcessEvents, msSetTime, msTempoAt,
    msGetNumAutomatableParameters, msGetParameterQuantization, msIOChanged,
    msNeedIdle, msSizeWindow, msGetSampleRate, msGetBlockSize,
    msGetInputLatency, msGetOutputLatency, msGetPreviousPlug, msGetNextPlug,
    msWillReplaceOrAccumulate, msGetCurrentProcessLevel, msGetAutomationState,
    msOfflineStart, msOfflineRead, msOfflineWrite, msOfflineGetCurrentPass,
    msOfflineGetCurrentMetaPass, msSetOutputSampleRate,
    msGetOutputSpeakerArrangement, msGetVendorString, msGetProductString,
    msGetVendorVersion, msVendorSpecific, msCanDo, msGetLanguage,
    msOpenWindow, msCloseWindow, msGetDirectory, msUpdateDisplay,
    msBeginEdit, msEndEdit, msOpenFileSelector, msCloseFileSelector,
    msEditFile, msGetChunkFile, msGetInputSpeakerArrangement
};

/* longitudes de cadena del SDK */
#define MAX_PROG_NAME 24
#define MAX_PARAM_STR 8
#define MAX_VENDOR_STR 64
#define MAX_PRODUCT_STR 64
#define MAX_EFFECT_NAME 32
#define MAX_LABEL 64
#define MAX_SHORT_LABEL 8
#define MAX_CATEG_LABEL 24

/* VstPinProperties (effGetInputProperties / effGetOutputProperties) */
typedef struct {
    char    label[MAX_LABEL];
    vst_i32 flags;
    vst_i32 arrangementType;
    char    shortLabel[MAX_SHORT_LABEL];
    char    future[48];
} PinProperties;

/* VstParameterProperties (effGetParameterProperties) */
typedef struct {
    float   stepFloat, smallStepFloat, largeStepFloat;
    char    label[MAX_LABEL];
    vst_i32 flags;
    vst_i32 minInteger, maxInteger, stepInteger, largeStepInteger;
    char    shortLabel[MAX_SHORT_LABEL];
    int16_t displayIndex;
    int16_t category;
    int16_t numParametersInCategory;
    int16_t reserved;
    char    categoryLabel[MAX_CATEG_LABEL];
    char    future[16];
} ParamProperties;

/* VstTimeInfo (audioMasterGetTime) — layout del SDK 2.4 */
typedef struct {
    double  samplePos;
    double  sampleRate;
    double  barPosCycle;
    double  aaaTimeSig;
    double  aaaTimeSigNume;
    double  aaaTimeSigDenom;
    double  smpteOffset;
    double  smpteFrameRate;
    double  samplesToNextClock;
    vst_i32 flags;
} TimeInfo;

enum {
    tiRunning       = 1 << 0,
    tiCue           = 1 << 1,
    tiBar           = 1 << 2,
    tiVideo         = 1 << 3,
    tiTempoValid    = 1 << 4,
    tiBarsValid     = 1 << 5,
    tiClockValid    = 1 << 6,
    tiSMTEOffsetValid = 1 << 7,
    tiNoTempo       = 1 << 8,
    tiTimeSigValid  = 1 << 9,
    tiSamplePosValid= 1 << 10,
    tiFrameRateValid= 1 << 11
};

#endif

/* Añadido para chirimbolo (host): rect del editor y precisiones de proceso */
typedef struct VstRect {
    int16_t top, left, bottom, right;
} VstRect;

/* opSetProcessPrecision (77): 0 = float32, 1 = float64 */
enum { VST2_PRECISION_FLOAT32 = 0, VST2_PRECISION_FLOAT64 = 1 };

/* VstParameterInfo (opGetParameterProperties solo da propiedades; para texto
 * completo se usa opGetParamName/Label/Display con buffer de MAX_PARAM_STR) */
