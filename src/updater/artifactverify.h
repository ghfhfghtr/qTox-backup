/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef QTOX_ARTIFACT_VERIFY_H
#define QTOX_ARTIFACT_VERIFY_H
#include <wincrypt.h>

/* 文件形态与哈希校验集中实现，不能靠主程序内嵌的字串猜安装包类型。 */
static int up_read_at(HANDLE file, LONG offset, void* data, DWORD size)
{
    DWORD got = 0;
    return offset >= 0 && SetFilePointer(file, offset, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER
        && ReadFile(file, data, size, &got, NULL) && got == size;
}

static int up_pe_info(HANDLE file, DWORD* overlay, WORD* machine, WORD* magic, WORD* characteristics)
{
    IMAGE_DOS_HEADER dos;
    DWORD signature;
    IMAGE_FILE_HEADER pe;
    if (!up_read_at(file, 0, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE
        || dos.e_lfanew < 0 || dos.e_lfanew > 1024 * 1024
        || !up_read_at(file, dos.e_lfanew, &signature, sizeof(signature))
        || signature != IMAGE_NT_SIGNATURE
        || !up_read_at(file, dos.e_lfanew + 4, &pe, sizeof(pe))
        || pe.NumberOfSections == 0 || pe.NumberOfSections > 96
        || !up_read_at(file, dos.e_lfanew + 24, magic, sizeof(*magic))) return 0;
    *overlay = 0;
    *machine = pe.Machine;
    *characteristics = pe.Characteristics;
    for (WORD i = 0; i < pe.NumberOfSections; ++i) {
        IMAGE_SECTION_HEADER section;
        LONG offset = dos.e_lfanew + 24 + pe.SizeOfOptionalHeader + i * sizeof(section);
        if (!up_read_at(file, offset, &section, sizeof(section))
            || section.SizeOfRawData > 0x7fffffff
            || section.PointerToRawData > 0x7fffffff - section.SizeOfRawData) return 0;
        DWORD end = section.PointerToRawData + section.SizeOfRawData;
        if (end > *overlay) *overlay = end;
    }
    return *overlay > 0 && *overlay <= 0x7fffffff;
}

static int up_is_nsis(const char* path)
{
    HANDLE file = up_CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    DWORD overlay = 0, got = 0;
    WORD machine = 0, magic = 0, characteristics = 0;
    unsigned char bytes[4096];
    int found = 0;
    if (up_pe_info(file, &overlay, &machine, &magic, &characteristics)
        && SetFilePointer(file, overlay, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER
        && ReadFile(file, bytes, sizeof(bytes), &got, NULL)) {
        const unsigned char signature[] = {0xef,0xbe,0xad,0xde,'N','u','l','l','s','o','f','t','I','n','s','t'};
        for (DWORD i = 0; i + sizeof(signature) <= got; ++i)
            if (memcmp(bytes + i, signature, sizeof(signature)) == 0) { found = 1; break; }
    }
    CloseHandle(file);
    return found;
}

static int up_valid_program(const char* path)
{
    HANDLE file = up_CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    DWORD overlay;
    WORD machine, magic, characteristics;
    int valid = up_pe_info(file, &overlay, &machine, &magic, &characteristics)
        && machine == IMAGE_FILE_MACHINE_AMD64 && magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC
        && !(characteristics & IMAGE_FILE_DLL);
    CloseHandle(file);
    return valid && !up_is_nsis(path);
}

static int up_matches_hash(const char* path, const char* expected)
{
    if (!expected || strlen(expected) != 64) return 0;
    HCRYPTPROV provider = 0;
    HCRYPTHASH hash = 0;
    HANDLE file = INVALID_HANDLE_VALUE;
    int valid = 0;
    unsigned char buffer[65536], digest[32];
    DWORD got = 0, size = sizeof(digest);
    if (!CryptAcquireContextW(&provider, NULL, NULL, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)
        || !CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash)) goto done;
    file = up_CreateFile(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) goto done;
    for (;;) {
        if (!ReadFile(file, buffer, sizeof(buffer), &got, NULL)) goto done;
        if (!got) break;
        if (!CryptHashData(hash, buffer, got, 0)) goto done;
    }
    if (CryptGetHashParam(hash, HP_HASHVAL, digest, &size, 0) && size == 32) {
        char text[65];
        for (int i = 0; i < 32; ++i) sprintf(text + 2*i, "%02x", digest[i]);
        text[64] = 0;
        valid = _stricmp(text, expected) == 0;
    }
done:
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (hash) CryptDestroyHash(hash);
    if (provider) CryptReleaseContext(provider, 0);
    return valid;
}
#endif
