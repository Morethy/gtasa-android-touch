#include "pcsave.h"
#include "GenericGameStorage.h"
#include "../Core/FileMgr.h"
#include "../Renderer/font.h"
#include "../Text/messages.h"
#include "../Text/text.h"
#include <stdio.h>
#include <string.h>
// the original's file works out Camera.h and handlingMgr.h's constants at startup (851c30-851cd0, #383)
#include "../Core/Camera.h"
#include "../Vehicles/handlingMgr.h"

// InitUserDirectories, not in Android: PC calls it where Android calls CFileMgr::SetDirMyDocuments
#include "../win/osw.h"

C_PcSave PcSaveHelper;
// in .bss here, where Android initialises it to "GTASAsf"
char DefaultPCSaveFileName[MAX_PATH];
char TopLineEmptyFile[27] = "THIS FILE IS NOT VALID YET";

void C_PcSave::SetSaveDirectory(const char *pDirName)
{
    sprintf(DefaultPCSaveFileName, "%s\\%s", pDirName, "GTASAsf");
#if defined(GTA_PORT)
    fprintf(stderr, "save: save directory '%s'\n", DefaultPCSaveFileName);
#endif
}

Int8 C_PcSave::SaveSlot(int8 SlotNum)
{
    CGenericGameStorage::MakeValidSaveName(SlotNum);
    PcSaveHelper.ErrorCode = NO_ERR_SUCCESS;
    InitUserDirectories();
    CGenericGameStorage::DoGameSpecificStuffBeforeSave();

    if (CGenericGameStorage::GenericSave(0))
        return NO_ERR_SUCCESS;

    return SAVE_NOT_SUCCESS_WRITE_ERR;
}

void C_PcSave::GenerateGameFilename(int SlotIndex, char *pString)
{
    sprintf(pString, "%s%i%s", DefaultPCSaveFileName, SlotIndex + 1, ".b");
}

bool C_PcSave::DeleteSlot(int8 SlotNumber)
{
    PcSaveHelper.ErrorCode = NO_ERR_SUCCESS;

    char FileToUse[MAX_PATH];
    s_native FileHandle = 0;
    int AmountWritten = 0;  // AmountWritten, AmountToGo unused: libGTASA's DWARF (452 const 0, 453 const 300000)
    int AmountToGo = 300000;

    sprintf(FileToUse, "%s%i.b", DefaultPCSaveFileName, SlotNumber + 1);

    DeleteFileA(FileToUse);

    FileHandle = CFileMgr::OpenFile(FileToUse, "rb");
    if (FileHandle)
    {
        CFileMgr::CloseFile(FileHandle);
        return false;
    }

    return true;
}

// the file's out-of-line copies of GetSlotPC (619020) and GetSlotFileNamePC (619030) show it used them, but not where:
// they're used here for every ms_Slots write and ms_SlotFileName access, which compile the same as the arrays.
// GetSlotPC is libGTASA's (GenericGameStorage.h:202, returning int32 *), which Android's text never calls
void C_PcSave::PopulateSlotInfo()
{
    char FileToOpen[MAX_PATH];
    char SaveDateTime[SAVE_SLOT_DATE_LENGTH];
    int SlotIndex;
    s_native FileHandle = 0;
    char *MonthName = NULL;
    bool FileDataNotCorrupt = true;  // unused: libGTASA's DWARF (202, const 1)
    char *TempCorruptedMessage;  // the original's DWARF names it and declares it here
    CSimpleVariablesSaveStructure slotData;

    PcSaveHelper.ErrorCode = NO_ERR_SUCCESS;

    for (SlotIndex = 0; SlotIndex < NUM_SAVE_SLOTS; SlotIndex++)
    {
        *CGenericGameStorage::GetSlotPC(SlotIndex) = SLOT_FREE;
        CGenericGameStorage::GetSlotFileNamePC(SlotIndex)[0] = 0;
        CGenericGameStorage::ms_SlotSaveDate[SlotIndex][0] = 0;
    }

    for (SlotIndex = 0; SlotIndex < NUM_SAVE_SLOTS; SlotIndex++)
    {
        GenerateGameFilename(SlotIndex, FileToOpen);

        FileHandle = CFileMgr::OpenFile(FileToOpen, "rb");
#if defined(GTA_PORT)
        fprintf(stderr, "slot %d: '%s' %s\n", SlotIndex, FileToOpen, FileHandle ? "opened" : "missing");
#endif

        if (FileHandle)
        {
            // past the first block's tag ("BLOCK")
            CFileMgr::Seek(FileHandle, SAVE_BLOCK_TAG_LENGTH, 0);
            CFileMgr::Read(FileHandle, (char *)&slotData, sizeof(slotData));
            if (strncmp((char *)slotData.m_MissionName, TopLineEmptyFile, sizeof(TopLineEmptyFile) - 1) != 0)
            {
                *CGenericGameStorage::GetSlotPC(SlotIndex) = SLOT_FILLED;
                memcpy(CGenericGameStorage::GetSlotFileNamePC(SlotIndex), slotData.m_MissionName,
                       SAVE_MISSION_NAME_LENGTH * sizeof(GxtChar));
                CGenericGameStorage::GetSlotFileNamePC(SlotIndex)[SAVE_MISSION_NAME_LENGTH] = 0;
            }
#if defined(GTA_PORT)
            else
                fprintf(stderr, "slot %d: empty-file name '%.24s'\n", SlotIndex, (char *)slotData.m_MissionName);
#endif
            CFileMgr::CloseFile(FileHandle);
        }

        if (CGenericGameStorage::GetSlot(SlotIndex) == SLOT_FILLED)
        {
            if (!CGenericGameStorage::CheckDataNotCorrupt(SlotIndex, FileToOpen))
            {
#if defined(GTA_PORT)
                fprintf(stderr, "slot %d: corrupt (checksum or version)\n", SlotIndex);
#endif
                // Android's text nests the Get call as the first argument, but the DWARF has this variable: cl evaluates
                // arguments right to left, and the original calls Get before any push
                TempCorruptedMessage = TheText.Get("FEC_SLC");
                CMessages::InsertNumberInString(TempCorruptedMessage, SlotIndex + 1, -1, -1, -1, -1, -1,
                                                CGenericGameStorage::GetSlotFileNamePC(SlotIndex));
            }
            else
            {
                // the original's own copy: it copies the 16-byte SYSTEMTIME into a frame slot of its own before the
                // switch (reading slotData's in place is 287 bytes off). PC-only code: the DWARF's body is Android's
                SYSTEMTIME SaveTime = slotData.m_SaveTime;
                switch (SaveTime.wMonth)
                {
                case 1:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH1"));
                    break;
                case 2:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH2"));
                    break;
                case 3:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH3"));
                    break;
                case 4:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH4"));
                    break;
                case 5:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH5"));
                    break;
                case 6:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH6"));
                    break;
                case 7:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH7"));
                    break;
                case 8:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH8"));
                    break;
                case 9:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH9"));
                    break;
                case 10:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH10"));
                    break;
                case 11:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH11"));
                    break;
                case 12:
                    MonthName = GxtCharToAsciiForSaveLoad(TheText.Get("MONTH12"));
                    break;
                }
                sprintf(SaveDateTime, "%02d %s %04d %02d:%02d:%02d", SaveTime.wDay, MonthName, SaveTime.wYear,
                        SaveTime.wHour, SaveTime.wMinute, SaveTime.wSecond);
                AsciiToGxtChar(SaveDateTime, CGenericGameStorage::ms_SlotSaveDate[SlotIndex]);
            }
        }
    }
}
