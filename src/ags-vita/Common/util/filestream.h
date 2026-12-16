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
//
// FileStream class is a IStreamBase implementation for std files.
// Can wrap an arbitrary FILE* pointer with or without ownership, including
// standard streams like stdin and stdout.
//
//=============================================================================
#ifndef __AGS_CN_UTIL__FILESTREAM_H
#define __AGS_CN_UTIL__FILESTREAM_H

#include <stdio.h>
#include <functional>
#include "util/bufferedstream.h"
#include "util/file.h" // TODO: extract filestream mode constants
#include "util/memory_compat.h"

namespace AGS
{
namespace Common
{

class FileStream : public StreamBase
{
public:
    struct CloseNotifyArgs
    {
        String Filepath;
        StreamMode WorkMode;
    };

    // definition of function called when file closes
    typedef std::function<void(const CloseNotifyArgs &args)> FFileCloseNotify;

    static FFileCloseNotify FileCloseNotify;

    // Represents an open file object
    // The constructor may raise std::runtime_error if 
    // - there is an issue opening the file (does not exist, locked, permissions, etc)
    // - the open mode could not be determined
    FileStream(const String &file_name, FileOpenMode open_mode, StreamMode work_mode);
    // Constructs a file stream over an open FILE handle;
    // Take an ownership over it and will close upon disposal
    static std::unique_ptr<FileStream> OwnHandle(FILE *file, StreamMode work_mode)
        { return std::unique_ptr<FileStream>(new FileStream(file, true, work_mode)); }
    // Constructs a file stream over an open FILE handle;
    // does NOT take an ownership over it
    static std::unique_ptr<FileStream> WrapHandle(FILE *file, StreamMode work_mode)
        { return std::unique_ptr<FileStream>(new FileStream(file, false, work_mode)); }
    ~FileStream() override;

    // Tells which open mode was used when opening a file.
    FileOpenMode GetFileOpenMode() const { return _openMode; }
    // Tells which mode the stream is working in, which defines
    // supported io operations, such as reading, writing, seeking, etc.
    // Invalid streams return kStream_None to indicate that they are not functional.
    StreamMode GetMode() const override { return _workMode; }

    // Tells if there were errors during previous io operation(s);
    // the call to GetError() *resets* the error record.
    bool    GetError() const override;
    // Is end of stream
    bool    EOS() const override;
    // Total length of stream (if known)
    soff_t  GetLength() const override;
    // Current position (if known)
    soff_t  GetPosition() const override;

    size_t  Read(void *buffer, size_t size) override;
    int32_t ReadByte() override;
    size_t  Write(const void *buffer, size_t size) override;
    int32_t WriteByte(uint8_t b) override;

    soff_t  Seek(soff_t offset, StreamSeek origin) override;

    bool    Flush() override;
    void    Close() override;

private:
    FileStream(FILE *file, bool own, StreamMode work_mode);
    void    Open(const String &file_name, FileOpenMode open_mode, StreamMode work_mode);

    FILE         *_file = nullptr;
    bool          _ownHandle = false;
    FileOpenMode  _openMode = kFile_None;
    StreamMode    _workMode = kStream_None;
#if defined(__vita__)
    bool    VitaCanReopen() const;
    bool    VitaReopen(soff_t target_pos) const;
    static constexpr size_t kVitaReadBufSize = 16u * 1024u;
    mutable int      _vitaFd = -1;
    mutable soff_t   _vitaSize = 0;
    mutable bool     _vitaUseDirectIo = false;
    mutable uint32_t _vitaEpoch = 0;
    mutable soff_t   _vitaPos = 0;
    mutable std::unique_ptr<uint8_t[]> _vitaBuf;
    mutable soff_t   _vitaBufStart = 0;
    mutable size_t   _vitaBufLen = 0;
#endif
};

#if defined(__vita__)
// Notifies FileStream that PS Vita suspend/resume may have invalidated open
// kernel SceUID file descriptors; read-only streams lazily reopen on next I/O.
void     VitaNotifyFileHandlesInvalidated();
uint32_t VitaGetFileHandleEpoch();
uint32_t VitaGetFileReopenCount();
#endif


// A helper class that creates a buffered stream over a FileStream object
class BufferedFileStream : public BufferedStream
{
public:
    BufferedFileStream(const String &file_name, FileOpenMode open_mode, StreamMode work_mode)
        : BufferedStream(std::make_unique<FileStream>(file_name, open_mode, work_mode)) {}
    BufferedFileStream(const String &file_name, soff_t start_pos, soff_t end_pos,
                       FileOpenMode open_mode, StreamMode work_mode)
        : BufferedStream(std::make_unique<FileStream>(file_name, open_mode, work_mode), start_pos, end_pos) {}
};

} // namespace Common
} // namespace AGS

#endif // __AGS_CN_UTIL__FILESTREAM_H
