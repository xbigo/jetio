# File devices

Decisions for the devices over files. They are implemented one kind at a time; what is not listed as implemented is a plan.

## Kinds

Streams and maps are separate implementations, each independent of the other, composed with adaptors (a map to a stream, a stream to a map: `reader_to_view`, `writer_to_view`).

| Role | Names | Status |
| --- | --- | --- |
| Stream | `file_reader`, `file_writer`, `file_device` (reads and writes, like `memory_device`) | POSIX and Windows implemented (`io/file_stream.hpp`) |
| Sequential stream | `sequence_reader`, `sequence_writer`, `sequence_device`, over a handle that the caller opened: a pipe, a socket, a terminal | POSIX and Windows implemented (`io/sequence_stream.hpp`), see below |
| Map | `file_rd_map`, `file_wr_map`, `file_map` (`read_map`, `write_map`) | POSIX and Windows implemented (`io/file_map.hpp`) |
| View | `file_rd_view`, `file_wr_view` (the objects `view_rd` and `view_wr` return, like `buffer_rd_view`) | Implemented (`io/file_map.hpp`) |

`*_view` stays the suffix of view objects, so the map devices are `*_map`. No `std::FILE`: it has no size and no `fsync` of its own, and a buffer that the devices do not have.

## Interface and implementation

Each class is a handle (pimpl) on an implementation that the library keeps private. The implementation is one template over the access (read, write, read and write), so the three classes share it and a function exists only where the access allows it. The classes hold a `std::unique_ptr`, so a device is movable, not copyable. A device is always open, which is the invariant the constructor establishes: it throws `io_error` if the file cannot be opened, and nothing else leaves a device that holds no file but a move (a precondition of every operation, which is checked against the null pointer, as a critical contract, where the operations reach the implementation: the price is a comparison, and a moved from device is caught instead of dereferenced; the invariant itself is checked once, in the constructor that takes the implementation, which every other constructor and `make` end in, so it is established in one place). The state is that of the copies of a single pass input iterator that was advanced: only destruction and assignment are valid. A query for it (`is_open()`) was left out on purpose, so that no validity test comes before the operations of a device. A pimpl by derivation, an object that is its own implementation behind a factory, was considered and not taken: it makes the device a pointer, which the operations and the adaptors would have to look through, and a value type that holds a pointer composes with them as it is.

## Native handle

Each stream has `native_handle()`, a `noexcept` query for the handle of the system (`native_handle_type`: `int` on POSIX, `void *`, which is a `HANDLE`, on Windows, so the header needs no header of the system), for what the library does not do. The device owns it: it is valid while the device is, it is closed by the device, and the caller must not close it. A device that was moved from has none (a critical precondition, like every operation). A handle has one operator: the device is it, and the position of the file is the position of the device (see [Streams](#streams)), so the caller does not read, write or seek through the handle while the device has it; a query that does not move the position (`fstat`, `flock`) is what the handle is for. Releasing a handle out of a device is not done: it would make a device that holds nothing, which is the state of a moved from one, so it waits for a use.

### Taking a handle

`file_reader(adopt, handle)`, and the same for the writer and the device, with `make(adopt, handle)` giving the `std::expected` (the tag is `adopt`, beside `borrow` of the strings). The decisions:

- The device owns the handle and closes it, as any it opened; there is no borrowing, which would be a flag that every destructor tests. To keep the handle the caller gives a duplicate (`dup`, `DuplicateHandle`); the `stdout` of a program is one to be duplicated.
- The handle has to be of a file that has a position, since the device seeks and says its `offset` and `size`: a pipe, a socket or a terminal would have an error at those calls. It is refused when it is taken, with `errc::invalid_seek` (the constructor throws `io_error`, `make` gives the code). They are a different kind of device, one with no offset, which this is not (see [Sequential devices](#sequential-devices)).
- The test for it is the query for the position (`lseek(fd, 0, SEEK_CUR)`; on Windows `GetFileType` for a disk file, then `SetFilePointerEx`). The device starts at the position the handle has, since it is the position of the device, so a file that was read up to a header is taken from there.
- The handle is the caller's until the construction succeeds, also if it throws (the allocation); the library closes only what it opened.
- What is a precondition and not checked: that the handle is open for what the class does (a write only handle to the reader is an error of each read, not undefined); on Windows that it is not overlapped (`FILE_FLAG_OVERLAPPED`: the calls are synchronous, without an `OVERLAPPED`); on POSIX that it is not `O_APPEND` (a write goes to the end, where the `offset` of the device is not). An invalid handle is a critical contract violation.


## Sequential devices

`sequence_reader`, `sequence_writer` and `sequence_device` (`io/sequence_stream.hpp`) are devices over a handle that has no position: a pipe, a socket, a terminal, the standard streams. What these have in common is that the bytes only go forward, in sequence, which a file is not. The name is not the concept `sequence` of the protocol, which is the capability of having an offset and which these lack; `channel` was not taken, since the name may be wanted for multi thread support later. They are not the file devices with a weaker check: a file device has a position to seek and to say, which a pipe has not, and a class whose `seek` fails at run time would move the capability of the type into a test of each call. The protocol says what a device can do by its concepts, so these have fewer: no `offset`, `seek`, `seek_forward`, `size`, `is_eof`, `truncate`, `sync`. They are `reader` and `writer` only (`sequence_device` both, for a socket), so algorithms that need a position do not accept them, at compile time, and those that only read and write (`read_full`, `copy`) take them as they take a file.

- Creation is `sequence_reader(adopt, handle)` and the same for the other two; there is no path and no open. The class is a pimpl over an implementation that is private to the library, as the file devices are, with `native_handle()` and the moved from state (destroy and assign only, critical check in `impl_()`). Nothing is refused, so no `make` and no error of the constructor: what can fail is the allocation, which propagates, and then the handle is still the caller's. The rule of ownership is that of [Taking a handle](#taking-a-handle): the device owns it, closes it (the destructor drops a failure, `close` reports it); the caller gives a duplicate to keep one. An invalid handle is a critical contract violation.
- `read` is `read(2)` (`ReadFile` on Windows), `write` is `write(2)` (`WriteFile`), at most 1 GiB per call; a short read or write is not an error. The end of data is an empty read: `read` returning 0, and on Windows `ERROR_BROKEN_PIPE` and `ERROR_HANDLE_EOF`, which are how the system says it. An interrupted call is retried.
- What is a precondition and not checked: the handle is open for what the class does; it is blocking (an `EAGAIN` or `WSAEWOULDBLOCK` would be a retry that the device cannot do for the caller, and it is reported as the error the system gave); on Windows it is not overlapped.
- The errors are the codes of the system, not renamed: a write to a pipe whose reader is gone is `errc::broken_pipe`, a socket that was reset is `errc::connection_reset`. They are what the caller handles, and a name of our own would hide which. The library does not touch the disposition of signals: a program that writes to a pipe or socket ignores `SIGPIPE` itself, or the process ends before the error is given.
- No `sync` (`fsync` of a pipe is `EINVAL`): a device that is flushed is a file, and a file that has a position is a file device.
- Sockets of Windows (`SOCKET`) are not `HANDLE`s for this purpose (they need `recv` and `send`, and the startup of Winsock) and are left out; a pipe and the console of Windows are handles and are in. A console gives bytes of its code page through `ReadFile`, which is what the device passes on.
- Not decided, for when a use comes: `offset` as the count of bytes that went through (it would make the device a `sequence`), and `seek_forward` by reading and dropping, as `generator_device` does for a sequential generator.

## Maps

A map gives views: a part of the file mapped into memory (`mmap`; `CreateFileMappingW` and `MapViewOfFile` on Windows), so the bytes are read and written in place, with no copy (the copy is `reader_to_view` of [io protocol](io-protocol.md), for what has no map). The decisions:

- A map is its own kind, not an operation of the streams: it has no offset and reads nothing, only `view_rd` (`file_rd_map`), `view_wr` (`file_wr_map`) or both (`file_map`), with `size`, and for the writing ones `sync` and `truncate`. It is made as a stream is (the path and `open_mode`, `make`, `adopt`, `native_handle()`), and is built on one: a `file_rd_map` holds a `file_reader`, the others a `file_device`, so the opening, the closing, the size and the state of a moved from device are the streams'. A write map holds a `file_device`, not a `file_writer`: the system maps a file for writing only if it is open for reading too.
- A view is a value of its own, `file_rd_view` or `file_wr_view` (`address()`), movable and not copyable, empty by default and when moved from (an adaptor needs a view that can be made empty to report an error with). It owns the mapping and unmaps it, so it does not depend on the map that made it and outlives it (the protocol allows a view to be valid for shorter, not longer; this is the documented exception). On Windows the section that the view needs is made for each view and closed at once, the view keeps it.
- The mapped range starts at a multiple of the granularity of the system (the page size, the allocation granularity on Windows), and the view starts inside it, at the offset that was asked for. The unit of the system is not seen by the caller.
- `view_rd`: an unknown end is the end of the file; a range beyond the end, or a file that has no size (not a regular file: `size` is `unknown_size`), is `errc::invalid_argument`; a range that does not fit in memory is `errc::value_too_large`; an empty range is an empty view and maps nothing. It is shared (`MAP_SHARED`), so the bytes are those of the file now, including what a view for writing wrote.
- `view_wr`: as `view_rd`, and the file becomes as long as the end of the range if it was shorter (`truncate`, so the new bytes are zero and it is sparse where the system makes it so: a write to a page that the disk cannot back is a fault of the process). It never makes the file shorter. What is written reaches the file without a call.
- Not checked, a precondition: the file is not made shorter while a view of it is alive, by the process (`truncate` of the map, or a stream) or by another: what is read or written past the end of the file is a fault of the process (`SIGBUS`, an access violation), not an error. Windows refuses the truncation of a mapped file, POSIX does not, and the views are not tracked by the map, so neither is checked. It is a property of every mapping of a file, and the reason that a file that others may change is read with a stream.
- `sync` is the `fsync` (`FlushFileBuffers`) of the file. On Linux that writes the pages of the mappings too; on Windows it is not promised that it does (the call for a view is `FlushViewOfFile`), and the library has no flush of a view: durability of what went through a view is the system's, as the protocol says of `sync` (coarse). Left for a use that needs it.
- Not done: mapping with the protection or the advice (`madvise`, huge pages) of the caller, a private (copy on write) mapping, a map that keeps a view of the whole file and gives parts of it (a view each time is one system call and gives an independent object), a view of an adopted handle that is not a regular file.

## Streams

The behavior is the same on both systems; this is the POSIX form, and the differences of Windows follow it.

- A file handle has one operator, the device: there is no cooperation of several users of one handle, which is also what the protocol says (a device is not thread safe, and concurrency is made of adaptors). So the device does not keep an offset, and does not use `pread` and `pwrite`, which would suggest that the handle can be shared. The offset is the position of the file: `read` and `write` are `read(2)` and `write(2)`, `offset` is `lseek(fd, 0, SEEK_CUR)` and `seek` is `lseek(fd, off, SEEK_SET)`, so they are system calls that can fail (they take an `ec`, and are not `noexcept`). Two devices of the same path are two opens, with a position each; a handle that is shared (`dup`, inherited by a child, `DuplicateHandle`) shares the position, and is not a use of the library. There is no cached size: `size` is `fstat`, and only a regular file has one: of any other file (`/dev/zero`, a block device) it is `unknown_size`, since the system says 0 for a device, which would make `is_eof` true where a read gives data. `is_eof` of an unknown size is false, as of `zero_device`.
- `read` returns at most 1 GiB per call, which is allowed because a read may be short. A write that would pass the largest offset of the file system is an error of the system (`file_too_large`).
- Interrupted calls (`EINTR`) are retried, except `close`.
- The destructor closes the file as well as it can and drops a failure; a caller that wants to see it calls `close(ec)` (see [close](io-protocol.md#close)). There is no `close_ec` in the constructors: an `ec` that the object keeps beyond the call is a lifetime to respect, and a third way to report besides the exception and the `std::expected` of `make`. A failed open leaves nothing to close: there is no device.
- The `io_error` that a failed open throws says which file (`cannot open <path>`): the constructor has the path at hand, and the device keeps none. `make` gives the error code only, since its caller has the path.
- Creation is the constructor, which throws, or the static function `make` with the same arguments, which gives `std::expected<device, error_code>` (see [io protocol](io-protocol.md)): `open_mode` is `existing`, `create`, `create_new` (`O_EXCL`) or `empty` (`O_TRUNC`). Files are opened with `O_CLOEXEC` and mode 0666 before the umask. Whether a file is exclusive or shared between processes is a matter of the implementation, not of the protocol.
- File offsets are 64 bit on every system: `_FILE_OFFSET_BITS=64` is defined by both targets, and the code fails to compile if `off_t` is narrower.

### Flags and temporary files

- `open_flags` (to be combined with `|`) is the last argument of the constructors and of `make` of the writing devices (`file_writer`, `file_device`, `file_wr_map`, `file_map`); a reader opens what exists and has none. `create_parent_dir` makes the missing directories above the file before the open, for the modes that may create it (not for `existing`); a failure of that is the error of the open. `remove_on_close` removes the file when the device is closed or destroyed: on Windows the system does it (`FILE_FLAG_DELETE_ON_CLOSE`, with `DELETE` access, and the file is shared for deleting, so others may open the name meanwhile); on POSIX the device keeps the native path and calls `unlink` after the `close`, and a failure of it is reported by `close` (the first failure of the close and the unlink), not by the destructor. A crash leaves the file on POSIX.
- `temp_file` and `make_temp_file` (`io/temp_file.hpp`) are functions, not a class: they make a new file with a name of a prefix and random digits that no file has, in `temp_directory()` (the directory of the system for temporary files) or in a given directory, open for reading and writing (`create_new` and `remove_on_close`; a name in use is tried again with another), and give the device and the name as a `std::pair<file_device, path>`. `temp_file` throws, `make_temp_file` gives the `std::expected`. The file is removed when the device is closed or destroyed, so there is nothing to own but the device.

### Windows

- `ReadFile` and `WriteFile` are called without an `OVERLAPPED`, on a handle that is not overlapped, so they wait and use the position of the file; `offset` is `SetFilePointerEx` with `FILE_CURRENT` and zero, `seek` is `SetFilePointerEx` with `FILE_BEGIN`. `size` is `GetFileSizeEx`, `sync` is `FlushFileBuffers`, `truncate` is `SetFileInformationByHandle` with the end of file. `ERROR_HANDLE_EOF` is an empty read. Errors are `std::system_category()` codes, which compare equal to the `std::errc` values of POSIX (`no_such_file_or_directory`, `file_exists`, `permission_denied`).
- `open_mode` is `OPEN_EXISTING`, `OPEN_ALWAYS`, `CREATE_NEW` or `CREATE_ALWAYS`. The file is shared for reading, writing and deleting, as on POSIX. The handle is not inherited by a child process (the default of `CreateFileW`), as `O_CLOEXEC` does on POSIX. `empty` is `CREATE_ALWAYS`, which does not truncate a file that is hidden or a system file (the open fails with `permission_denied`); `O_TRUNC` has no such limit, and `OPEN_ALWAYS` then `SetEndOfFile` would not have it either, but it costs a second call and is not atomic, for a file that is rare. A directory is refused with `permission_denied`, where POSIX says `is_a_directory`.
- The path is converted by `to_native`; one that cannot be converted (see [path](path.md)) is an error of the open. A path of more than 260 units fails in `CreateFileW` unless the system allows long paths (not done, see [path](path.md)).

## Paths

The type is `jio::path`, for now `std::filesystem::path`. That is a stand-in, which does not follow the decision below. The decision:

- A path is immutable, and its content is always UTF-8. It is converted to what the operating system wants only at the call of the system API.
- A path is the only way to name a file: no function takes a string, since a string carries no encoding, which has been a source of mistakes in the past.

The system API is called only in `io/detail/file_stream_posix.ipp` and `io/detail/file_stream_windows.ipp`, so replacing the type touches that file and the signatures.

## Tests

`tests/unit/file_stream.cpp` runs against the compiled (static) library in every preset, on Linux and on Windows (MSVC, in CI). The header-only and the shared build were built and tested once, by hand; they have no preset yet.
