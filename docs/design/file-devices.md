# File devices

Decisions for the devices over files. They are implemented one kind at a time; what is not listed as implemented is a plan.

## Kinds

Streams and maps are separate implementations, each independent of the other, composed with adaptors (a map to a stream, a stream to a map: `reader_to_view`, `writer_to_view`).

| Role | Names | Status |
| --- | --- | --- |
| Stream | `file_reader`, `file_writer`, `file_device` (reads and writes, like `memory_device`) | POSIX and Windows implemented (`file_stream.hpp`) |
| Map | `file_rd_map`, `file_wr_map`, `file_map` (`read_map`, `write_map`) | Planned |
| View | `file_rd_view`, `file_wr_view` (the objects `view_rd` and `view_wr` return, like `buffer_rd_view`) | Planned |

`*_view` stays the suffix of view objects, so the map devices are `*_map`. No `std::FILE`: it has no `pread`, no size and no `fsync` of its own.

## Interface and implementation

Each class is a handle (pimpl) on an implementation that the library keeps private. The implementation is one template over the access (read, write, read and write), so the three classes share it and a function exists only where the access allows it. The classes hold a `std::unique_ptr`, so a device is movable, not copyable. A device is always open, which is the invariant the constructor establishes: it throws `io_error` if the file cannot be opened, and nothing else leaves a device that holds no file but a move (a precondition of every operation, which is checked against the null pointer, as a critical contract, where the operations reach the implementation: the price is a comparison, and a moved from device is caught instead of dereferenced; the invariant itself is checked once, in the constructor that takes the implementation, which every other constructor and `make` end in, so it is established in one place). The state is that of the copies of a single pass input iterator that was advanced: only destruction and assignment are valid. A query for it (`is_open()`) was left out on purpose, so that no validity test comes before the operations of a device. A pimpl by derivation, an object that is its own implementation behind a factory, was considered and not taken: it makes the device a pointer, which the operations and the adaptors would have to look through, and a value type that holds a pointer composes with them as it is.

## Native handle

Each stream has `native_handle()`, a `noexcept` query for the handle of the system (`native_handle_type`: `int` on POSIX, `void *`, which is a `HANDLE`, on Windows, so the header needs no header of the system), for what the library does not do. The device owns it: it is valid while the device is, it is closed by the device, and the caller must not close it. A device that was moved from has none (a critical precondition, like every operation). The devices do not use the position of the file (`pread`, or an offset in the `OVERLAPPED`), so what the caller does with it, a seek for one, does not change what the device reads and writes. Releasing a handle out of a device is not done: it would make a device that holds nothing, which is the state of a moved from one, so it waits for a use.

### Taking a handle

`file_reader(adopt, handle)`, and the same for the writer and the device, with `make(adopt, handle)` giving the `std::expected` (the tag is `adopt`, beside `borrow` of the strings). The decisions:

- The device owns the handle and closes it, as any it opened; there is no borrowing, which would be a flag that every destructor tests. To keep the handle the caller gives a duplicate (`dup`, `DuplicateHandle`); the `stdout` of a program is one to be duplicated.
- The handle has to be of a file that has a position, since the device reads and writes at an offset of its own (`pread`) and the reader says `size` and `is_eof`: a pipe, a socket or a terminal would have an error at every call and a wrong size. It is refused when it is taken, with `errc::invalid_seek` (the constructor throws `io_error`, `make` gives the code). They are a different kind of device, one with no offset, which this is not.
- The test for it is the query that gives the offset the device starts at: the position of the handle (`lseek(fd, 0, SEEK_CUR)`; on Windows `GetFileType` for a disk file, then `SetFilePointerEx`), so a file that was read up to a header is taken from there.
- The handle is the caller's until the construction succeeds, also if it throws (the allocation); the library closes only what it opened. On success `close_ec` is cleared, as for a file that was opened.
- What is a precondition and not checked: that the handle is open for what the class does (a write only handle to the reader is an error of each read, not undefined); on Windows that it is not overlapped (`FILE_FLAG_OVERLAPPED`: the offset is given in an `OVERLAPPED` of a synchronous call); on POSIX that it is not `O_APPEND` (`pwrite` appends and ignores the offset). An invalid handle is a critical contract violation.


## Streams

The behavior is the same on both systems; this is the POSIX form, and the differences of Windows follow it.

- Every read and write is `pread` or `pwrite` at the offset the device keeps, so devices of the same file do not move each other, and there is no cached size: `size` is `fstat`. `seek` only sets the offset.
- `read` returns at most 1 GiB per call, which is allowed because a read may be short. A transfer that would pass the largest offset is cut; a write at that offset is an error (`file_too_large`).
- Interrupted calls (`EINTR`) are retried, except `close`.
- The destructor closes the file as well as it can. If the constructor (or `make`) was given a `close_ec`, a failure of the close is reported through it (and it is cleared on success, like any operation); it must outlive the device. Without one the failure is dropped. A failed open leaves it as it was: there is no device to close.
- The `io_error` that a failed open throws says which file (`cannot open <path>`): the constructor has the path at hand, and the device keeps none. `make` gives the error code only, since its caller has the path.
- Creation is the constructor, which throws, or the static function `make` with the same arguments, which gives `std::expected<device, error_code>` (see [io protocol](io-protocol.md)): `open_mode` is `existing`, `create`, `create_new` (`O_EXCL`) or `empty` (`O_TRUNC`). Files are opened with `O_CLOEXEC` and mode 0666 before the umask. Whether a file is exclusive or shared between processes is a matter of the implementation, not of the protocol.
- File offsets are 64 bit on every system: `_FILE_OFFSET_BITS=64` is defined by both targets, and the code fails to compile if `off_t` is narrower.

### Windows

- Every read and write gives its offset in an `OVERLAPPED` (the handle is not overlapped, so the call waits), so the offset is kept by the device as on POSIX. `size` is `GetFileSizeEx`, `sync` is `FlushFileBuffers`, `truncate` is `SetFileInformationByHandle` with the end of file. `ERROR_HANDLE_EOF` is an empty read. Errors are `std::system_category()` codes, which compare equal to the `std::errc` values of POSIX (`no_such_file_or_directory`, `file_exists`, `permission_denied`).
- `open_mode` is `OPEN_EXISTING`, `OPEN_ALWAYS`, `CREATE_NEW` or `CREATE_ALWAYS`. The file is shared for reading, writing and deleting, as on POSIX. The handle is not inherited by a child process (the default of `CreateFileW`), as `O_CLOEXEC` does on POSIX. `empty` is `CREATE_ALWAYS`, which does not truncate a file that is hidden or a system file (the open fails with `permission_denied`); `O_TRUNC` has no such limit, and `OPEN_ALWAYS` then `SetEndOfFile` would not have it either, but it costs a second call and is not atomic, for a file that is rare. A directory is refused with `permission_denied`, where POSIX says `is_a_directory`.
- The path is converted by `to_native`; one that cannot be converted (see [path](path.md)) is an error of the open. A path of more than 260 units fails in `CreateFileW` unless the system allows long paths (not done, see [path](path.md)).

## Paths

The type is `jio::path`, for now `std::filesystem::path`. That is a stand-in, which does not follow the decision below. The decision:

- A path is immutable, and its content is always UTF-8. It is converted to what the operating system wants only at the call of the system API.
- A path is the only way to name a file: no function takes a string, since a string carries no encoding, which has been a source of mistakes in the past.

The system API is called only in `detail/file_stream_posix.ipp` and `detail/file_stream_windows.ipp`, so replacing the type touches that file and the signatures.

## Tests

`tests/unit/file_stream.cpp` runs against the compiled (static) library in every preset, on Linux and on Windows (MSVC, in CI). The header-only and the shared build were built and tested once, by hand; they have no preset yet.
