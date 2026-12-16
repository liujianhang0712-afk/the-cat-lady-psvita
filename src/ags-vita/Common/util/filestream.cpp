//=============================================================================
//
// Adventure Game Studio (AGS)
//
// Copyright (C) 1999-2011 Chris Jones and 2011-2026 various contributors
// The full list of copyright holders can be found in the Copyright.txt
// file, which is part of this source code distribution.
//
// The AGS source code is provided under the Artistic License 2.0.
// A copy of this license can be found in the file License.txt and at
// https://opensource.org/license/artistic-2-0/
//
//=============================================================================
#include "util/filestream.h"
#include <cstring>
#include <stdexcept>
#include "util/stdio_compat.h"
#if defined(__vita__)
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#endif

namespace AGS
{
namespace Common
{

#if defined(__vita__)
static volatile uint32_t s_vita_file_epoch = 0;
static volatile uint32_t s_vita_file_reopens = 0;

void VitaNotifyFileHandlesInvalidated()
{
    __atomic_add_fetch(&s_vita_file_epoch, 1u, __ATOMIC_SEQ_CST);
}

uint32_t VitaGetFileHandleEpoch()
{
    return __atomic_load_n(&s_vita_file_epoch, __ATOMIC_ACQUIRE);
}

uint32_t VitaGetFileReopenCount()
{
    return __atomic_load_n(&s_vita_file_reopens, __ATOMIC_RELAXED);
}

bool FileStream::VitaCanReopen() const
{
    return _ownHandle && !_path.IsEmpty() &&
           ((_workMode & kStream_Read) != 0) &&
           ((_workMode & kStream_Write) == 0);
}

bool FileStream::VitaReopen(soff_t target_pos) const
{
    if (!VitaCanReopen())
        return false;

    if (_vitaUseDirectIo)
    {
        if (_vitaFd >= 0)
        {
            sceIoClose(_vitaFd);
            _vitaFd = -1;
        }
        SceUID nfd = -1;
        for (int attempt = 0; attempt < 10; ++attempt)
        {
            nfd = sceIoOpen(_path.GetCStr(), SCE_O_RDONLY, 0);
            if (nfd >= 0)
                break;
            sceKernelDelayThread(25 * 1000);
        }
        if (nfd < 0)
            return false;
        _vitaFd = static_cast<int>(nfd);
        _vitaEpoch = VitaGetFileHandleEpoch();
        __atomic_add_fetch(&s_vita_file_reopens, 1u, __ATOMIC_RELAXED);
        _vitaPos = (target_pos >= 0) ? target_pos : 0;
        _vitaBufLen = 0u;
        return true;
    }

    String mode = File::GetCMode(_openMode, _workMode);
    if (mode.IsEmpty())
        return false;

    FILE *&file_ref = const_cast<FILE *&>(_file);
    if (file_ref)
    {
        fclose(file_ref);
        file_ref = nullptr;
    }

    FILE *nf = nullptr;
    for (int attempt = 0; attempt < 10; ++attempt)
    {
        nf = ags_fopen(_path.GetCStr(), mode.GetCStr());
        if (nf)
            break;
        sceKernelDelayThread(25 * 1000);
    }
    if (!nf)
        return false;

    file_ref = nf;
    _vitaEpoch = VitaGetFileHandleEpoch();
    __atomic_add_fetch(&s_vita_file_reopens, 1u, __ATOMIC_RELAXED);

    if (target_pos > 0)
    {
        if (ags_fseek(file_ref, (file_off_t)target_pos, SEEK_SET) != 0)
            return false;
    }
    _vitaPos = target_pos;
    return true;
}
#endif

FileStream::FFileCloseNotify FileStream::FileCloseNotify = nullptr;

FileStream::FileStream(const String &file_name, FileOpenMode open_mode, StreamMode work_mode)
    : StreamBase()
    , _file(nullptr)
    , _openMode(open_mode)
    , _workMode(work_mode)
{
    Open(file_name, open_mode, work_mode);
}

FileStream::FileStream(FILE *file, bool own, StreamMode work_mode)
    : StreamBase()
    , _file(file)
    , _ownHandle(own)
{
    if (_file)
    {
        _openMode = kFile_Open;
        _workMode = static_cast<StreamMode>(work_mode | kStream_Seek);
    }
}

FileStream::~FileStream()
{
    Close();
}

bool FileStream::GetError() const
{
    if (!_file)
        return false;
    bool err = ferror(_file) != 0;
    clearerr(_file);
    return err;
}

void FileStream::Close()
{
#if defined(__vita__)
    if (_vitaUseDirectIo)
    {
        if (_vitaFd >= 0)
        {
            sceIoClose(_vitaFd);
            _vitaFd = -1;
        }
        _vitaUseDirectIo = false;
        _vitaSize = 0;
        _vitaPos = 0;
        _vitaBuf.reset();
        _vitaBufStart = 0;
        _vitaBufLen = 0u;
    }
#endif
    if (_file && _ownHandle)
    {
        fclose(_file);
    }
    _file = nullptr;
    _ownHandle = false;
    if (FileCloseNotify)
    {
        CloseNotifyArgs args;
        args.Filepath = _path;
        args.WorkMode = _workMode;
        FileCloseNotify(args);
    }
    _openMode = kFile_None;
    _workMode = kStream_None;
#if defined(__vita__)
    _vitaPos = 0;
#endif
}

bool FileStream::Flush()
{
#if defined(__vita__)
    if (_vitaUseDirectIo)
        return true;
#endif
    if (!_file)
        return false;
    return fflush(_file) == 0;
}

bool FileStream::EOS() const
{
#if defined(__vita__)
    if (_vitaUseDirectIo)
        return _vitaPos >= _vitaSize;
#endif
    if (!_file)
        return true;
    return feof(_file) != 0;
}

soff_t FileStream::GetLength() const
{
#if defined(__vita__)
    if (_vitaUseDirectIo)
        return _vitaSize;
    if (VitaCanReopen() && (!_file || _vitaEpoch != VitaGetFileHandleEpoch()))
    {
        if (!VitaReopen(_vitaPos))
            return 0;
    }
#endif
    if (!_file)
        return 0;
    soff_t pos = (soff_t)ags_ftell(_file);
    ags_fseek(_file, 0, SEEK_END);
    soff_t end = (soff_t)ags_ftell(_file);
    ags_fseek(_file, pos, SEEK_SET);
    return end;
}

soff_t FileStream::GetPosition() const
{
#if defined(__vita__)
    if (_vitaUseDirectIo || !_file)
        return _vitaPos;
#endif
    return static_cast<soff_t>(ags_ftell(_file));
}

size_t FileStream::Read(void *buffer, size_t size)
{
    if (size == 0u)
        return 0u;
#if defined(__vita__)
    if (_vitaUseDirectIo)
    {
        if (_vitaPos >= _vitaSize)
            return 0u;
        const size_t avail = static_cast<size_t>(_vitaSize - _vitaPos);
        const size_t want = (size < avail) ? size : avail;
        uint8_t *dst = static_cast<uint8_t*>(buffer);
        size_t total = 0u;

        // 1) Serve hit from the 16 KB read-ahead buffer (0 syscalls).
        if (_vitaBufLen > 0u && _vitaPos >= _vitaBufStart &&
            _vitaPos < _vitaBufStart + static_cast<soff_t>(_vitaBufLen))
        {
            const size_t off = static_cast<size_t>(_vitaPos - _vitaBufStart);
            const size_t in_buf = _vitaBufLen - off;
            const size_t take = (want < in_buf) ? want : in_buf;
            memcpy(dst, _vitaBuf.get() + off, take);
            _vitaPos += static_cast<soff_t>(take);
            total += take;
            if (total == want)
                return total;
        }

        if (_vitaFd < 0 || _vitaEpoch != VitaGetFileHandleEpoch())
        {
            if (!VitaReopen(_vitaPos))
                return total;
        }

        // 2) Small remaining reads (< 16 KB): fill 16 KB read-ahead buffer in 1 syscall
        // so sequential header / metadata / ReadByte / ReadInt32 loops stay in RAM.
        const size_t rem_after_buf = want - total;
        if (rem_after_buf < kVitaReadBufSize)
        {
            if (!_vitaBuf)
                _vitaBuf.reset(new uint8_t[kVitaReadBufSize]);
            const size_t file_rem = static_cast<size_t>(_vitaSize - _vitaPos);
            const size_t to_fill = (file_rem < kVitaReadBufSize) ? file_rem : kVitaReadBufSize;
            int got = sceIoPread(_vitaFd, _vitaBuf.get(), static_cast<SceSize>(to_fill), static_cast<SceOff>(_vitaPos));
            if (got < 0)
            {
                if (!VitaReopen(_vitaPos))
                    return total;
                got = sceIoPread(_vitaFd, _vitaBuf.get(), static_cast<SceSize>(to_fill), static_cast<SceOff>(_vitaPos));
            }
            if (got <= 0)
                return total;
            _vitaBufStart = _vitaPos;
            _vitaBufLen = static_cast<size_t>(got);
            const size_t take = (rem_after_buf < _vitaBufLen) ? rem_after_buf : _vitaBufLen;
            memcpy(dst + total, _vitaBuf.get(), take);
            _vitaPos += static_cast<soff_t>(take);
            total += take;
            if (total == want)
                return total;
        }

        // 3) Large reads (>= 16 KB): zero-copy direct sceIoPread straight into caller buffer.
        while (total < want)
        {
            const size_t rem = want - total;
            int got = sceIoPread(_vitaFd, dst + total, static_cast<SceSize>(rem), static_cast<SceOff>(_vitaPos));
            if (got < 0)
            {
                if (!VitaReopen(_vitaPos))
                    break;
                got = sceIoPread(_vitaFd, dst + total, static_cast<SceSize>(rem), static_cast<SceOff>(_vitaPos));
                if (got <= 0)
                    break;
            }
            else if (got == 0)
            {
                break;
            }
            _vitaPos += static_cast<soff_t>(got);
            total += static_cast<size_t>(got);
        }
        return total;
    }
    if (VitaCanReopen())
    {
        if (!_file || _vitaEpoch != VitaGetFileHandleEpoch())
        {
            if (!VitaReopen(_vitaPos))
                return 0u;
        }
        const soff_t start_pos = _vitaPos;
        size_t got = fread(buffer, sizeof(uint8_t), size, _file);
        if (got < size && (ferror(_file) || (got == 0u && !feof(_file))))
        {
            clearerr(_file);
            if (VitaReopen(start_pos))
                got = fread(buffer, sizeof(uint8_t), size, _file);
        }
        _vitaPos = start_pos + static_cast<soff_t>(got);
        return got;
    }
#endif
    if (!_file)
        return 0u;
    return fread(buffer, sizeof(uint8_t), size, _file);
}

int32_t FileStream::ReadByte()
{
#if defined(__vita__)
    if (_vitaUseDirectIo)
    {
        if (_vitaBufLen > 0u && _vitaPos >= _vitaBufStart &&
            _vitaPos < _vitaBufStart + static_cast<soff_t>(_vitaBufLen))
        {
            const uint8_t ch = _vitaBuf[static_cast<size_t>(_vitaPos - _vitaBufStart)];
            _vitaPos++;
            return static_cast<int32_t>(ch);
        }
        uint8_t ch = 0;
        return (Read(&ch, 1u) == 1u) ? static_cast<int32_t>(ch) : EOF;
    }
    if (VitaCanReopen())
    {
        if (!_file || _vitaEpoch != VitaGetFileHandleEpoch())
        {
            if (!VitaReopen(_vitaPos))
                return EOF;
        }
        int32_t ch = fgetc(_file);
        if (ch == EOF && (ferror(_file) || !feof(_file)))
        {
            clearerr(_file);
            if (VitaReopen(_vitaPos))
                ch = fgetc(_file);
        }
        if (ch != EOF)
            _vitaPos++;
        return ch;
    }
#endif
    if (!_file)
        return EOF;
    return fgetc(_file);
}

size_t FileStream::Write(const void *buffer, size_t size)
{
    if (!_file)
        return 0u;
    return fwrite(buffer, sizeof(uint8_t), size, _file);
}

int32_t FileStream::WriteByte(uint8_t val)
{
    if (!_file)
        return EOF;
    return fputc(val, _file);
}

soff_t FileStream::Seek(soff_t offset, StreamSeek origin)
{
    int stdclib_origin;
    switch (origin)
    {
    case kSeekBegin:    stdclib_origin = SEEK_SET; break;
    case kSeekCurrent:  stdclib_origin = SEEK_CUR; break;
    case kSeekEnd:      stdclib_origin = SEEK_END; break;
    default: return -1;
    }

#if defined(__vita__)
    if (_vitaUseDirectIo)
    {
        soff_t target = _vitaPos;
        switch (origin)
        {
        case kSeekBegin:   target = offset; break;
        case kSeekCurrent: target = _vitaPos + offset; break;
        case kSeekEnd:     target = _vitaSize + offset; break;
        default: return -1;
        }
        if (target < 0)
            target = 0;
        if (target > _vitaSize)
            target = _vitaSize;
        _vitaPos = target;
        return _vitaPos;
    }
    if (VitaCanReopen())
    {
        if (!_file || _vitaEpoch != VitaGetFileHandleEpoch())
        {
            if (origin == kSeekBegin)
                return VitaReopen(offset) ? _vitaPos : -1;
            if (!VitaReopen(_vitaPos))
                return -1;
        }
        int rc = ags_fseek(_file, (file_off_t)offset, stdclib_origin);
        if (rc != 0)
        {
            clearerr(_file);
            if (origin == kSeekBegin)
                return VitaReopen(offset) ? _vitaPos : -1;
            if (!VitaReopen(_vitaPos))
                return -1;
            rc = ags_fseek(_file, (file_off_t)offset, stdclib_origin);
        }
        if (rc == 0)
        {
            soff_t pos = static_cast<soff_t>(ags_ftell(_file));
            if (pos >= 0)
                _vitaPos = pos;
            return pos;
        }
        return -1;
    }
#endif
    if (!_file)
        return -1;
    return (ags_fseek(_file, (file_off_t)offset, stdclib_origin) == 0) ?
        ags_ftell(_file) : -1;
}

void FileStream::Open(const String &file_name, FileOpenMode open_mode, StreamMode work_mode)
{
#if defined(__vita__)
    // Use direct kernel sceIoOpen + sceIoPread for read-only files on Vita:
    // eliminates newlib 1KB stdio buffer overhead, double fseek+ftell syscalls,
    // and keeps Seek/GetLength completely zero-syscall.
    if (open_mode == kFile_Open &&
        ((work_mode & kStream_Read) != 0) &&
        ((work_mode & kStream_Write) == 0))
    {
        SceUID fd = sceIoOpen(file_name.GetCStr(), SCE_O_RDONLY, 0);
        if (fd < 0)
            throw std::runtime_error("Error opening file.");
        SceOff sz = sceIoLseek(fd, 0, SCE_SEEK_END);
        if (sz < 0)
        {
            sceIoClose(fd);
            throw std::runtime_error("Error determining file size.");
        }
        _file = nullptr;
        _ownHandle = true;
        _path = file_name;
        _openMode = open_mode;
        _workMode = static_cast<StreamMode>(work_mode | kStream_Seek);
        _vitaFd = static_cast<int>(fd);
        _vitaSize = static_cast<soff_t>(sz);
        _vitaUseDirectIo = true;
        _vitaEpoch = VitaGetFileHandleEpoch();
        _vitaPos = 0;
        _vitaBufStart = 0;
        _vitaBufLen = 0u;
        return;
    }
#endif
    String mode = File::GetCMode(open_mode, work_mode);
    if (mode.IsEmpty())
        throw std::runtime_error("Error determining open mode");
    _file = ags_fopen(file_name.GetCStr(), mode.GetCStr());
    if (_file == nullptr)
        throw std::runtime_error("Error opening file.");
    _ownHandle = true;
    _path = file_name;
    _openMode = open_mode;
    _workMode = static_cast<StreamMode>(work_mode | kStream_Seek);
#if defined(__vita__)
    _vitaFd = -1;
    _vitaSize = 0;
    _vitaUseDirectIo = false;
    _vitaEpoch = VitaGetFileHandleEpoch();
    _vitaPos = 0;
#endif
}

} // namespace Common
} // namespace AGS
