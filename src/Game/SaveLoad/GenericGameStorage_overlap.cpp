// the original's file works out Camera.h and handlingMgr.h's constants at startup (850620-8506c0, #383)
#include "../Core/Camera.h"
#include <new>
#include "../Audio/AERadioTrackManager.h"
#include "../Buildings/IplStore.h"
#include "../Control/cheat.h"
#include "../Control/entryexits.h"
#include "../Control/gamelogic.h"
#include "../Control/gangwars.h"
#include "../Control/garages.h"
#include "../Control/pathfind.h"
#include "../Control/pickups.h"
#include "../Control/restart.h"
#include "../Control/script.h"
#include "../Control/setpieces.h"
#include "../Control/shopping.h"
#include "../Control/stuntjump.h"
#include "../Control/tag.h"
#include "../Core/FileMgr.h"
#include "../Core/General.h"
#include "../Core/KeyGen.h"
#include "../Core/Pad.h"
#include "../Core/Pools.h"
#include "pcsave.h"
#include "GenericGameStorage.h"
#include "../Core/Stats.h"
#include "../Core/World.h"
#include "../Core/player.h"
#include "../Core/zones.h"
#include "../FrontEnd/Radar.h"
#include "../Peds/Gangs.h"
#include "../Peds/PedType.h"
#include "../Renderer/Streaming.h"
#include "../Renderer/specialfx.h"
#include "../Vehicles/cargen.h"
#include <stdio.h>
#include <string.h>

// PC's save is always this long (198 KB), the checksum in its last 4 bytes. Our name, not the original's
#define SAVE_FILE_SIZE 0x31800

static void MakeSaveNameSave(char *pName);

// The end is `if (!bCloseSuccess) return false;` with FixPadsAfterSave after it: Android's line table (libGTASA.so) has
// the test at line 392 and FixPadsAfterSave at 395 with one indent, outside the test. Written as
// `if (bCloseSuccess) { FixPadsAfterSave(); return true; } return false;` cl kept the wrong copy of the ms_bFailed exit.
bool CGenericGameStorage::GenericSave(int SlotNum)
{
    CSimpleVariablesSaveStructure simpleVars;

    ms_bFailed = false;

    if (!OpenFileForWriting())
        return false;

    ms_CheckSum = 0;

    for (int32 block = 0; block < BLOCK_NUMBLOCKS; block++)
    {
        if (!SaveDataToWorkBuffer(ms_BlockTagName, SAVE_BLOCK_TAG_LENGTH))
        {
            CloseFile();
            return false;
        }

        switch (block)
        {
        case BLOCK_SIMPLE_VARIABLES:
            simpleVars.Construct();
            ms_bFailed = !SaveDataToWorkBuffer(&simpleVars, sizeof(simpleVars));
            break;
        case BLOCK_SCRIPTS:
            CTheScripts::Save();
            break;
        case BLOCK_POOLS:
            CPools::Save();
            break;
        case BLOCK_GARAGES:
            CGarages::Save();
            break;
        case BLOCK_GAMELOGIC:
            CGameLogic::Save();
            break;
        case BLOCK_PATHS:
            ThePaths.Save();
            break;
        case BLOCK_PICKUPS:
            CPickups::Save();
            break;
        case BLOCK_PHONEINFO:
            break;
        case BLOCK_RESTART:
            CRestart::Save();
            break;
        case BLOCK_RADAR:
            CRadar::Save();
            break;
        case BLOCK_ZONES:
            CTheZones::Save();
            break;
        case BLOCK_GANGS:
            CGangs::Save();
            break;
        case BLOCK_CARGENERATORS:
            CTheCarGenerators::Save();
            break;
        case BLOCK_PEDGENERATORS:
            break;
        case BLOCK_AUDIOSCRIPTOBJECT:
            break;
        case BLOCK_PLAYERINFO:
            CWorld::Players[CWorld::PlayerInFocus].Save();
            break;
        case BLOCK_STATS:
            CStats::Save();
            break;
        case BLOCK_SETPIECES:
            CSetPieces::Save();
            break;
        case BLOCK_STREAMING:
            CStreaming::Save();
            break;
        case BLOCK_PEDTYPE:
            CPedType::Save();
            break;
        case BLOCK_TAGS:
            CTagManager::Save();
            break;
        case BLOCK_IPLS:
            CIplStore::Save();
            break;
        case BLOCK_SHOPPING:
            CShopping::Save();
            break;
        case BLOCK_GANGWARS:
            CGangWars::Save();
            break;
        case BLOCK_STUNTJUMPS:
            CStuntJumpManager::Save();
            break;
        case BLOCK_ENTRYEXIT:
            CEntryExitManager::Save();
            break;
        case BLOCK_RADIO:
            CAERadioTrackManager::Save();
            break;
        case BLOCK_USER_3DMARKERS:
            C3dMarkers::SaveUser3dMarkers();
            break;
        }

        if (ms_bFailed)
        {
            CloseFile();
            return false;
        }
    }

    // PC pads a save to SAVE_FILE_SIZE, writing out whole work buffers until the rest fits in this one
    while (ms_FilePos + ms_WorkBufferPos < SAVE_FILE_SIZE - SAVE_CHECKSUM_SIZE)
    {
        int diff = SAVE_FILE_SIZE - SAVE_CHECKSUM_SIZE - (ms_FilePos + ms_WorkBufferPos);
        if (ms_WorkBufferPos + diff >= SAVE_WORK_BUFFER_SIZE)
        {
            ms_WorkBufferPos = SAVE_WORK_BUFFER_SIZE;
            if (!SaveWorkBuffer(false))
            {
                CloseFile();
                return false;
            }
        }
        else
        {
            ms_WorkBufferPos += diff;
            break;
        }
    }

    if (!SaveWorkBuffer(true))
    {
        CloseFile();
        return false;
    }

    bool bCloseSuccess = CloseFile();

    strncpy(ms_SaveFileNameJustSaved, ms_ValidSaveName, MAX_PATH - 1);

    if (!bCloseSuccess)
        return false;

    CPad::FixPadsAfterSave();
    return true;
}

bool CGenericGameStorage::GenericLoad(bool &bWrongVersion)
{
    CSimpleVariablesSaveStructure simpleVarsCurrent, simpleVarsToLoad;
    uint32 versionNum;

    bWrongVersion = false;
    ms_bFailed = false;

    ms_CheckSum = 0;

    CCheat::ResetCheats();

    if (!OpenFileForReading(NULL, 0))
        return false;

    ms_bLoading = true;

#if defined(GTA_PORT)
    fprintf(stderr, "save: loading '%s', %u bytes\n", ms_LoadFileName, (unsigned)ms_FileSize);
#endif

    char tag[SAVE_BLOCK_TAG_LENGTH];

    for (int32 block = 0; block < BLOCK_NUMBLOCKS; block++)
    {
#if defined(GTA_PORT)
        fprintf(stderr, "save: block %d/%d at %u\n", block, BLOCK_NUMBLOCKS, (unsigned)ms_FilePos);
#endif
        if (!LoadDataFromWorkBuffer(tag, SAVE_BLOCK_TAG_LENGTH))
        {
#if defined(GTA_PORT)
            fprintf(stderr, "save: block %d tag read failed\n", block);
#endif
            CloseFile();
            return false;
        }

        if (CGeneral::faststrncmp(tag, ms_BlockTagName, SAVE_BLOCK_TAG_LENGTH) != 0)
        {
#if defined(GTA_PORT)
            fprintf(stderr, "save: block %d bad tag '%.5s'\n", block, tag);
#endif
            if (block > 0)
                ReportError((eBlocks)(block - 1), SLERROR_SYNC);
            // the simple variables are already applied: put the running game's back
            if (block == BLOCK_SIMPLE_VARIABLES + 1)
                simpleVarsCurrent.Extract(versionNum);
            CloseFile();
            ms_bLoading = false;
            return false;
        }

        switch (block)
        {
        case BLOCK_SIMPLE_VARIABLES:
            simpleVarsCurrent.Construct();
            ms_bFailed = !LoadDataFromWorkBuffer(&simpleVarsToLoad, sizeof(simpleVarsToLoad));
            if (!ms_bFailed)
            {
                simpleVarsToLoad.Extract(versionNum);
                // PC checks no version: the key is made and thrown away, and bWrongVersion stays false
                GetCurrentVersionNumber();
            }
            break;
        case BLOCK_SCRIPTS:
            CTheScripts::Load();
            break;
        case BLOCK_POOLS:
            if (CPools::Load())
                CTheScripts::DoScriptSetupAfterPoolsHaveLoaded();
            break;
        case BLOCK_GARAGES:
            CGarages::Load();
            break;
        case BLOCK_GAMELOGIC:
            CGameLogic::Load();
            break;
        case BLOCK_PATHS:
            ThePaths.Load();
            break;
        case BLOCK_PICKUPS:
            CPickups::Load();
            break;
        case BLOCK_PHONEINFO:
            break;
        case BLOCK_RESTART:
            CRestart::Load();
            break;
        case BLOCK_RADAR:
            CRadar::Load();
            break;
        case BLOCK_ZONES:
            CTheZones::Load();
            break;
        case BLOCK_GANGS:
            CGangs::Load();
            break;
        case BLOCK_CARGENERATORS:
            CTheCarGenerators::Load();
            break;
        case BLOCK_PEDGENERATORS:
            break;
        case BLOCK_AUDIOSCRIPTOBJECT:
            break;
        case BLOCK_PLAYERINFO:
            CWorld::Players[CWorld::PlayerInFocus].Load();
            break;
        case BLOCK_STATS:
            CStats::Load();
            break;
        case BLOCK_SETPIECES:
            CSetPieces::Load();
            break;
        case BLOCK_STREAMING:
            CStreaming::Load();
            break;
        case BLOCK_PEDTYPE:
            CPedType::Load();
            break;
        case BLOCK_TAGS:
            CTagManager::Load();
            break;
        case BLOCK_IPLS:
            CIplStore::Load();
            break;
        case BLOCK_SHOPPING:
            CShopping::Load();
            break;
        case BLOCK_GANGWARS:
            CGangWars::Load();
            break;
        case BLOCK_STUNTJUMPS:
            CStuntJumpManager::Load();
            break;
        case BLOCK_ENTRYEXIT:
            CEntryExitManager::Load();
            break;
        case BLOCK_RADIO:
            CAERadioTrackManager::Load();
            break;
        case BLOCK_USER_3DMARKERS:
            C3dMarkers::LoadUser3dMarkers();
            break;
        }

        if (ms_bFailed)
        {
#if defined(GTA_PORT)
            fprintf(stderr, "save: block %d failed\n", block);
#endif
            ReportError((eBlocks)block, SLERROR_LOAD);
            CloseFile();
            ms_bLoading = false;
            return false;
        }
    }

    ms_bLoading = false;

    if (!CloseFile())
        return false;

#if defined(GTA_PORT)
    fprintf(stderr, "save: all %d blocks loaded\n", BLOCK_NUMBLOCKS);
#endif

    DoGameSpecificStuffAfterSucessLoad();

    return true;
}

void CGenericGameStorage::ReportError(eBlocks block, eSaveLoadError error)
{
    char blockName[40];
    char message[100];

    switch (block)
    {
    case BLOCK_SIMPLE_VARIABLES:
        strcpy(blockName, "SIMPLE_VARIABLES");
        break;
    case BLOCK_SCRIPTS:
        strcpy(blockName, "SCRIPTS");
        break;
    case BLOCK_POOLS:
        strcpy(blockName, "POOLS");
        break;
    case BLOCK_GARAGES:
        strcpy(blockName, "GARAGES");
        break;
    case BLOCK_GAMELOGIC:
        strcpy(blockName, "GAMELOGIC");
        break;
    case BLOCK_PATHS:
        strcpy(blockName, "PATHS");
        break;
    case BLOCK_PICKUPS:
        strcpy(blockName, "PICKUPS");
        break;
    case BLOCK_PHONEINFO:
        strcpy(blockName, "PHONEINFO");
        break;
    case BLOCK_RESTART:
        strcpy(blockName, "RESTART");
        break;
    case BLOCK_RADAR:
        strcpy(blockName, "RADAR");
        break;
    case BLOCK_ZONES:
        strcpy(blockName, "ZONES");
        break;
    case BLOCK_GANGS:
        strcpy(blockName, "GANGS");
        break;
    case BLOCK_CARGENERATORS:
        strcpy(blockName, "CAR GENERATORS");
        break;
    case BLOCK_PEDGENERATORS:
        strcpy(blockName, "PED GENERATORS");
        break;
    case BLOCK_AUDIOSCRIPTOBJECT:
        strcpy(blockName, "AUDIO SCRIPT OBJECT");
        break;
    case BLOCK_PLAYERINFO:
        strcpy(blockName, "PLAYERINFO");
        break;
    case BLOCK_STATS:
        strcpy(blockName, "STATS");
        break;
    case BLOCK_SETPIECES:
        strcpy(blockName, "SET PIECES");
        break;
    case BLOCK_STREAMING:
        strcpy(blockName, "STREAMING");
        break;
    case BLOCK_PEDTYPE:
        strcpy(blockName, "PED TYPES");
        break;
    case BLOCK_TAGS:
        strcpy(blockName, "TAGS");
        break;
    case BLOCK_IPLS:
        strcpy(blockName, "IPLS");
        break;
    case BLOCK_SHOPPING:
        strcpy(blockName, "SHOPPING");
        break;
    case BLOCK_GANGWARS:
        strcpy(blockName, "GANGWARS");
        break;
    case BLOCK_STUNTJUMPS:
        strcpy(blockName, "STUNTJUMPS");
        break;
    case BLOCK_USER_3DMARKERS:
        strcpy(blockName, "USER3DMARKERS");
        break;
    }

    // the message is built but never shown; BLOCK_ENTRYEXIT and BLOCK_RADIO have no case, so blockName stays
    // uninitialised for them
    // the original's: saving errors say "Loading sync error" and sync errors "Saving error"
    switch (error)
    {
    case SLERROR_SAVE:
        sprintf(message, "Loading sync error: %s", blockName);
        break;
    case SLERROR_LOAD:
        sprintf(message, "Loading error: %s", blockName);
        break;
    case SLERROR_SYNC:
        sprintf(message, "Saving error: %s", blockName);
        break;
    }
}

bool CGenericGameStorage::SaveDataToWorkBuffer(void *pData, int32 SizeOfData)
{
    if (ms_bFailed)
        return false;

    if (SizeOfData <= 0)
        return true;

    if (ms_WorkBufferPos + SizeOfData > SAVE_WORK_BUFFER_SIZE)
    {
        int32 bufferSpaceLeft = SAVE_WORK_BUFFER_SIZE - ms_WorkBufferPos;

        if (!SaveDataToWorkBuffer(pData, bufferSpaceLeft))
            return false;

        SizeOfData -= bufferSpaceLeft;
        pData = (uint8 *)pData + bufferSpaceLeft;

        if (!SaveWorkBuffer(false))
            return false;
    }

    memcpy(&ms_WorkBuffer[ms_WorkBufferPos], pData, SizeOfData);
    ms_WorkBufferPos += SizeOfData;

    return true;
}

bool CGenericGameStorage::SaveWorkBuffer(bool bWithChecksum)
{
    if (ms_bFailed)
        return false;

    if (ms_WorkBufferPos > 0)
    {
        for (int32 i = 0; i < ms_WorkBufferPos; i++)
            ms_CheckSum += ms_WorkBuffer[i];

        if (bWithChecksum)
        {
            // no room left for the checksum: write this buffer out first
            if (ms_WorkBufferPos > SAVE_WORK_BUFFER_SIZE - SAVE_CHECKSUM_SIZE)
                SaveWorkBuffer(false);

            *(UInt32 *)&ms_WorkBuffer[ms_WorkBufferPos] = ms_CheckSum;
            ms_WorkBufferPos += SAVE_CHECKSUM_SIZE;
        }

        int32 amountWritten = CFileMgr::Write(ms_FileHandle, (char *)ms_WorkBuffer, ms_WorkBufferPos);

        if (CFileMgr::GetErrorReadWrite(ms_FileHandle) || amountWritten != ms_WorkBufferPos)
        {
            // the load codes, on the save path too
            PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_WRITE_ERR);
            if (!CloseFile())
                PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_CLOSE_ERR);

            strncpy(ms_SaveFileNameJustSaved, ms_ValidSaveName, MAX_PATH - 1);
            ms_bFailed = true;
            return false;
        }

        ms_FilePos += ms_WorkBufferPos;
        ms_WorkBufferPos = 0;
    }

    return true;
}

bool CGenericGameStorage::LoadDataFromWorkBuffer(void *pData, int32 SizeOfData)
{
    if (ms_bFailed)
        return false;

    if (SizeOfData <= 0)
        return true;

    if (ms_WorkBufferPos + SizeOfData > ms_WorkBufferSize)
    {
        int32 bufferSpaceLeft = SAVE_WORK_BUFFER_SIZE - ms_WorkBufferPos;

        if (!LoadDataFromWorkBuffer(pData, bufferSpaceLeft))
            return false;

        SizeOfData -= bufferSpaceLeft;
        pData = (uint8 *)pData + bufferSpaceLeft;

        if (!LoadWorkBuffer())
            return false;
    }

    memcpy(pData, &ms_WorkBuffer[ms_WorkBufferPos], SizeOfData);
    ms_WorkBufferPos += SizeOfData;

    return true;
}

bool CGenericGameStorage::LoadWorkBuffer()
{
    if (ms_bFailed)
        return false;

    UInt32 SizeOfData;

    if (ms_FilePos + SAVE_WORK_BUFFER_SIZE > ms_FileSize)
        SizeOfData = ms_FileSize - ms_FilePos;
    else
        SizeOfData = SAVE_WORK_BUFFER_SIZE;

    if (SizeOfData <= 0)
        return false;

    // Android's align4bytes
    if (SizeOfData != ((SizeOfData + 3) & ~3))
    {
#if defined(GTA_PORT)
        fprintf(stderr, "save: last chunk of %u bytes is not 4-aligned (pos %u, size %u)\n",
                (unsigned)SizeOfData, (unsigned)ms_FilePos, (unsigned)ms_FileSize);
#endif
        return false;
    }

    {
        int32 AmountRead = CFileMgr::Read(ms_FileHandle, (char *)ms_WorkBuffer, SizeOfData);

        if (CFileMgr::GetErrorReadWrite(ms_FileHandle) || AmountRead != SizeOfData)
        {
            PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_READ_ERR);
            if (!CloseFile())
                PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_CLOSE_ERR);

            ms_bFailed = true;
            return false;
        }
    }

    ms_FilePos += SizeOfData;
    ms_WorkBufferSize = SizeOfData;
    ms_WorkBufferPos = 0;

    return true;
}

bool CGenericGameStorage::OpenFileForReading(char *FileName, UInt32 SlotNumber)
{
    if (FileName)
    {
        strcpy(ms_LoadFileName, FileName);
        sprintf(ms_LoadFileNameWithPath, "%s%i%s", DefaultPCSaveFileName, SlotNumber + 1, ".b");
    }

    ms_FileHandle = CFileMgr::OpenFile(ms_LoadFileName, "rb");

#if defined(GTA_PORT)
    fprintf(stderr, "save: open '%s' -> %s\n", ms_LoadFileName, ms_FileHandle ? "ok" : "FAILED");
#endif

    if (ms_FileHandle == 0)
    {
        PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_OPEN_ERR);
        return false;
    }

    ms_FileSize = CFileMgr::GetTotalSize(ms_FileHandle);

    ms_FilePos = 0;
    ms_WorkBufferPos = ms_WorkBufferSize = SAVE_WORK_BUFFER_SIZE;

    if (ms_WorkBuffer == NULL)
        ms_WorkBuffer = new uint8[SAVE_WORK_BUFFER_SIZE + 1];

    return true;
}

bool CGenericGameStorage::OpenFileForWriting()
{
    ms_FileHandle = CFileMgr::OpenFile(ms_ValidSaveName, "wb");
    if (ms_FileHandle == 0)
    {
        PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_OPEN_ERR);
        return false;
    }

    ms_FilePos = 0;
    ms_WorkBufferPos = 0;

    if (ms_WorkBuffer == NULL)
        ms_WorkBuffer = new uint8[SAVE_WORK_BUFFER_SIZE + 1];

    return true;
}

bool CGenericGameStorage::CloseFile()
{
    if (ms_WorkBuffer)
    {
        delete[] ms_WorkBuffer;
        ms_WorkBuffer = NULL;
    }

    if (CFileMgr::CloseFile(ms_FileHandle) != 0)
        return false;
    return true;
}

bool CGenericGameStorage::CheckSlotDataValid(int SlotNumber)
{
    char fileName[MAX_PATH];

    PcSaveHelper.GenerateGameFilename(SlotNumber, fileName);

    if (CheckDataNotCorrupt(SlotNumber, fileName))
    {
        CStreaming::DeleteAllRwObjects();
#if defined(GTA_PORT)
        fprintf(stderr, "save: slot %d '%s' valid\n", SlotNumber, fileName);
#endif
        return true;
    }

#if defined(GTA_PORT)
    fprintf(stderr, "save: slot %d '%s' corrupt\n", SlotNumber, fileName);
#endif
    PcSaveHelper.SetErrorCode(LOAD_NOT_SUCCESS_FILE_CORRUPT);
    return false;
}

static void MakeSaveNameSave(char *pName)
{
    while (*pName != '\0' && *pName != '\n')
    {
        if (*pName == '?')
            *pName = ' ';
        pName++;
    }
}

void CGenericGameStorage::MakeValidSaveName(int SlotNumber)
{
    char BuildSaveName[MAX_PATH];

    BuildSaveName[0] = '\0';

    sprintf(BuildSaveName, "%s%i", DefaultPCSaveFileName, SlotNumber + 1);

    if (strlen(BuildSaveName) >= MAX_PATH - 3)
        BuildSaveName[MAX_PATH - 3] = '\0';

    strcat(BuildSaveName, ".b");

    strcpy(ms_ValidSaveName, BuildSaveName);

    MakeSaveNameSave(ms_ValidSaveName);
}

char *CGenericGameStorage::GetNameOfSavedGame(int SlotNumber)
{
    return ms_SlotFileName[SlotNumber];
}

uint32 CGenericGameStorage::GetCurrentVersionNumber()
{
    char versionStr[40];

    // PC's version is the key of the build's date and time: the original used __DATE__ and __TIME__, and these literals
    // are the original build's values (no redefinition of the macros or other system for them; maintainer, #3296,
    // closing #775)
    sprintf(versionStr, "%s%s", "Apr 28 2005", "10:28:55");

    return CKeyGen::GetKey(versionStr);
}

bool CGenericGameStorage::CheckDataNotCorrupt(int SlotNumber, char *FileName)
{
    int32 OurCheckSum = 0;
    int32 RealCheckSum;
    int32 i;
    bool bFailed = false;

    ms_bFailed = false;

    if (!OpenFileForReading(FileName, SlotNumber))
        return false;

    while (LoadWorkBuffer())
    {
        for (i = 0; i < ms_WorkBufferSize; i++)
            OurCheckSum += ms_WorkBuffer[i];
    }

    if (PcSaveHelper.GetErrorCode() != NO_ERR_SUCCESS)
        bFailed = true;

    // the file's last four bytes are the checksum of all the bytes before them: take them out of the sum
    if (ms_WorkBufferSize < SAVE_CHECKSUM_SIZE)
        bFailed = true;

    if (bFailed)
    {
        CloseFile();
        return false;
    }

    RealCheckSum = *(int32 *)&ms_WorkBuffer[ms_WorkBufferSize - SAVE_CHECKSUM_SIZE];

    for (i = 1; i <= SAVE_CHECKSUM_SIZE; i++)
        OurCheckSum -= ms_WorkBuffer[ms_WorkBufferSize - i];

    CloseFile();

    if (OurCheckSum == RealCheckSum)
        return true;
    return false;
}

#if defined(GTA_PORT)
// the ports read and write PC's saves (#4421, #4468): the simple variables open each one, with a SYSTEMTIME at 0x11e
// (16 bytes of WORDs; a platform layer that defines its own must keep that)
static_assert(sizeof(SYSTEMTIME) == 0x10, "SYSTEMTIME is 0x10 bytes in PC's saves");
static_assert(sizeof(CSimpleVariablesSaveStructure) == 0x138, "CSimpleVariablesSaveStructure is 0x138 bytes in PC's saves");
#endif
