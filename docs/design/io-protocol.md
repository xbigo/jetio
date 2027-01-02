# IO protocol

A device is any type with some of the operations below, each as a member function or as a free function found by argument dependent lookup, so a custom device need not be written in namespace `jio`; a free function takes precedence over a member, so a type can be extended or overridden from outside (a derived type can override an inherited member). Do not write an unconstrained function template with the name of an operation: it would also take over the types of this library that wrap yours. The operations of namespace `jio` (`jio::read`, ...) are customization point objects: they call the member or the free function, supply the default `error_code_ptr` argument and check the protocol-level contract. A concept names each capability.

The operations are objects, so they are not overloaded with functions of the same name: call them qualified (`jio::read(device, buf)`), because `using namespace jio` makes an unqualified `read` ambiguous where `::read` of `<unistd.h>` is declared. Code in namespace `jio` does not name a local variable or parameter `read`, `write`, `sync`, `size`, `offset`, `seek`, ... (clang's `-Wshadow`).

| Capability | Concept | Operation |
| --- | --- | --- |
| Offset | `sequence` | `offset` |
| Seek forward | `forward_access` | `seek_forward` (falls back to `seek`) |
| Seek anywhere | `random_access` | `seek` |
| Read | `reader` | `read` |
| End of data | `is_eofer` | `is_eof` |
| Size | `sizer` | `size` |
| Zero-copy read | `read_map` | `view_rd` |
| Write | `writer` | `write` |
| Flush | `syncer` | `sync` |
| Resize | `truncater` | `truncate` |
| Zero-copy write | `write_map` | `view_wr` |
| Options | `options` | `getopt`, `setopt` |

`read_view` and `write_view` describe what `view_rd` and `view_wr` return: anything with `address()`, or a pointer to such a thing.

## Conventions

- Sizes and offsets are bytes, 64 bit on every platform: sizes are `size64_t`, offsets (`offset`, the argument and the result of `seek` and `seek_forward`, the generator of `generator_device`) are `offset64_t`, never negative. `offset64_range` is half open; its end may be `unknown_offset`, meaning up to the end.
- `error_code_ptr ec`: null means failures are thrown as `io_error`; non-null means they are stored there, and it is cleared on success. A constructor is the exception: see below.
- The result and the error are reported apart: the result of an operation is what it did (the data, the size), never a mix of a value and an error, and the error is in `ec` or in the exception. An operation that fails has made no progress, unless it says so (a read or write that did some work before the failure returns it, and the failure comes with the next call).
- What an operation with an `ec` does not throw: the failures whose cause is the request or the environment, which the caller can foresee or influence: the open and the close with the system, the allocation of the buffers that the size of the request decides, the reads, the writes and the options through the system, the flow control. What is not covered is a failure of the process, which no request changes: the allocation of a fixed size (the object of a device), a signal, a system exception; it propagates (`std::bad_alloc`). Which side a case is on is decided by whether the caller can influence the failure with the request, and is written in the documentation of the function. The exceptions that the code of the caller throws (a custom device below an adaptor, a memory resource) propagate too, and a contract violation is not an error at all, see [contracts](contracts.md). A function that takes an `ec` is not `noexcept` for that reason.
- A failure that can be tried again does not leave the implementation: an interrupted call (`EINTR`) is retried inside, so the errors of the protocol are those that a retry would not change. A short read or write, and the end of data, are not errors.
- Seeking beyond the end is allowed. Reading there returns nothing; writing there extends the device if it can grow, and the gap reads as zero.
- A device is always left valid and usable after an error. An operation has made progress after an error only where it says so.

## Errors as values

`attempt(f, args...)` calls `f(args..., &ec)` and gives `std::expected<R, error_code>`, R being the result of `f`, so the operations compose with `and_then`, `transform` and `or_else`; it works for the operations of namespace `jio`, for members (`&file_reader::size`) and for any function that takes a trailing `error_code_ptr`. The value is dropped when there is an error, which loses nothing (a failed operation has made no progress, see above). It does not catch an exception: only the failures that are reported through `ec` become values. `then(f)`, `first_error` and `report` (`error.hpp`) are the tools to compose the operations over a range: `then(f)` is the stage of a pipeline that continues each `std::expected` of a range with `f`, `first_error` walks a lazy range of `std::expected<void, error_code>` and stops at the first error (the elements after it are not made), `report` gives the result of a chain to `ec` or throws it. The example is `docs/examples/errors_as_values.cpp`.

A constructor has no `ec` for its own failure: an object that a constructor could not make would be a device that holds nothing, a state every operation would have to exclude. So a type that can fail to be made has two ways to make it: the constructor, which throws, and the static function `make` (the same arguments), which gives `std::expected<T, error_code>` and is built on the same code, without an exception. The name `make` is the one for every such type, and is not a word of io on purpose. What is left is the device that was moved from, which no constructor can avoid.

## Views and truncate

After a successful `truncate` every view that the device gave before is invalid. A `truncate` that fails changes neither the size nor the views, and whether a device fails it while a view is alive is up to the implementation (a mapped file whose views hold the mapping can do that).

## Left out on purpose

- Positional operations (`read_at`, `write_at`). A device is not thread safe and carries no cost for threads; concurrent use is made of adaptors that give each user a cooperating device (see `multiplex_device`) and take care of the synchronization.
- Buffering. The protocol does not care whether a device buffers; it has no operation for it, and `sync` is the only one that speaks of durability. The devices of the library have no buffer; a buffer, if needed, is an adaptor (`buffered_reader`, `buffered_writer`), which composes with the other adaptors and keeps the devices simple.

## Protocol-level contracts

Checked by the operations of namespace `jio`, for every device, whether it provides them as members or as free functions. These are plain checks: debug builds only.

| Operation | Contract |
| --- | --- |
| `read` | Result is a prefix of the buffer. It may be shorter than the buffer, but it is empty only for an empty buffer, at the end of data or after an error (only the prefix is checked) |
| `write` | Result is the unwritten suffix of the buffer. It may be non empty without an error, but it is the whole buffer only for an empty buffer or after an error (only the suffix is checked) |
| `view_rd`, `view_wr` | Precondition `is_valid_range(rng)`; unless an error occurred, the view has `range_size(rng)` bytes when the end is known |
| `seek`, `seek_forward` | Precondition `off >= 0` |
| `seek_forward` | Precondition (audit): target is not before the current offset |

## Devices

| Device | Header | Capabilities |
| --- | --- | --- |
| `memory_device<Represent>` | `io/memory.hpp` | Everything the represent allows |
| `zero_device` | `io/pseudo.hpp` | Reads zeros, unknown size |
| `fill_device` | `io/pseudo.hpp` | Reads a repeated pattern, unknown size |
| `generator_device<Generator>` | `io/pseudo.hpp` | Reads the bytes of a generator, unknown size. `g(offset)` (positional, same byte for the same offset): random access. `g()` (sequential, e.g. a random number engine): forward access, skips by making and dropping bytes |
| `null_device` | `io/pseudo.hpp` | Discards writes, size 0 |
| `empty_device` | `io/pseudo.hpp` | No data, offset 0 |
| `bad_device<Policy>` | `io/bad_device.hpp` | A memory device whose operations the policy takes over: it may shorten a read or write, change the arguments, or give an error |
| `multiplex_device<Device>` | `io/adaptor.hpp` | Own offset over a shared random access device |
| `shift_device<Device>` | `io/adaptor.hpp` | Hides the first `shift` bytes of a forward access device |
| `sub_device<Device>` | `io/adaptor.hpp` | Window `[begin, end)` of a random access device, own offset |

### Pseudo devices

The devices with no storage accept every offset, and their data ends at the largest one, `unknown_offset` (which is also the unknown end of a range, so no byte lies there): a read or write that would pass it is cut there (a short transfer, which the protocol allows), `is_eof` is true there, and a `null_device` write at it reports `errc::file_too_large`, as the file devices do. The cut is computed with `saturating_cast` and `min`, not by saturating the offset, which would lose count of the bytes. A sequential `generator_device` cannot reach that offset in practice, since it skips by making the bytes.

`bad_device` is for tests of code that must cope with errors and short transfers. The policy has a member function for each operation it takes over, `foo(device, args..., ec)` with the memory device first, and decides whether and how the device does it, what is reported and what is returned; an operation without such a function goes to the device. The queries `offset`, `is_eof` and `size` are `const` functions of the policy. Policies in `jio::bad`: `after_bytes` (a number of bytes through, then errors), `on_call` (the operation with the number n, counting from 0, fails once), `at_most` (short reads and writes). It does not wrap another device: a policy over a given device would be a test of that device, and limiting a rate is an adaptor.

### Memory represents

`vector_buffer_represent` (growable, owns), `vector_ref_represent` (growable, borrowed: the vector and the offset are the caller's), `mutable_buffer_represent` and `const_buffer_represent` (fixed size, a buffer of the caller, the offset is in the represent). A custom represent has the members `data` and `pos`, or the accessors `data()`, `pos()` and `pos(size_t)`; `data` is a contiguous range of `std::byte`. Writing and truncating require a writable respectively resizable `data`.

A write to a fixed-size represent stores what fits, then reports `errc::no_space_on_device` and returns the rest. Every other memory device operation gives the strong guarantee.

### Views made by copying

`reader_to_view` makes a `read_map` of a reader and `writer_to_view` a `write_map` of a writer, at the price of a copy (`io/cache_view.hpp`). The other direction is `map_reader`, a `reader` of a `read_map`, and `map_writer`, a `writer` of a `write_map` (`io/map_stream.hpp`): they keep an own offset and copy through the views of the map, so that a map can be used where a stream is asked for (a parser, a `buffered_reader`). `map_reader` provides `sequence`, `random_access`, `forward_access`, `sizer` and `is_eofer`, and reads nothing beyond the data; `map_writer` writes at its offset and the map grows if it can, otherwise the error of `view_wr` is the error of the write, with no progress. `view_rd` reads the range into a `cache_rd_view`; the device moves to the begin of the range (forward only, if it cannot seek). `view_wr` gives a `cache_wr_view` whose bytes start as zeros and are written to the device when the view is destroyed. An unknown end of the range is the size of the device if it knows it, otherwise `errc::invalid_argument`. A range beyond the end of the data for `view_rd` is `errc::invalid_argument`.

A `cache_wr_view` writes its bytes to the device at `close(ec)`, or, if that was not called, when it is destroyed, as well as it can: the destructor drops a failure and throws nothing, so a caller that wants to see a failure calls `close`. `view_wr` does not keep the `ec` it is given, so the view has no lifetime to respect and may be made in any scope. A view that `view_wr` could not make (it reports the error and returns an empty view) writes nothing. Whether the bytes reach the device before `close` or the destruction is implementation defined. The protocol does not aim at strict durability: `sync` is its coarse way to make data durable, and code that needs control of each write uses a concrete device, where it has the `ec` of every operation.

`read_full` (`io/algorithm.hpp`) reads until the buffer is full, the data ends or an error occurs, since `read` may return less. `write` may take less than it is given as well (a socket does), so a caller that must write everything uses `write_all`, which calls it again with the unwritten rest and stops at the first error (it returns what is left). What `write` does with an empty buffer is up to the device, which does not block; doing nothing is the simplest.

### Close

An io resource class (a device, an adaptor, a map, a view) that does something that can fail when it is destroyed (writes back, closes a handle, flushes) has `close(ec)`, the concept `closable`. It does what the destructor would do and reports a failure as any operation does (`ec`, or an `io_error` without one), and leaves the object moved from: only destroying it and assigning to it are left, unless the documentation of the class says otherwise. The destructor is `close` with an `ec` of its own, whose failure is dropped (and a `try` around it, for what the code of the caller below an adaptor may throw): it reports nothing, and no constructor takes an `ec` for it. A caller that must know whether the data arrived calls `close`, as with `std::ofstream`.

`close` is called once: after it the object is moved from, and a `close` of an object that was closed or moved from is a violation of the precondition (critical for the devices), there is no exception to it. `close` and the destructor work together: the destructor releases what is left when `close` was not called, and `close` is the way to see a failure. `close` must be exception safe, and what it does when it throws is up to the class: it may have cleaned up (a handle is released by the first call, whatever it reports, as `close` of POSIX does, a second try would close the handle of somebody else), so that the destructor has nothing to do, or it may have kept what is left to do (`cache_wr_view`, `buffered_writer` keep the bytes that are not written) for the destructor. Whether the destructor calls `close` is the business of the implementer, not of the interface, which allows one call. Bytes that are not written yet stay where they are until a call has finished without throwing (`cache_wr_view`, `buffered_writer`), so the destructor writes them; the state that says "done" is set after the operation that may throw, not before. A `close` that reports through an `ec` is finished when it returns, also with an error, and drops what it could not write.

All the io resource classes have it, also those that have nothing to do on destruction (the memory and pseudo devices, the adaptors, the views of buffers), so that generic code can close what it is given: there it does nothing, clears `ec`, and the object stays usable, which a caller must not rely on. Where it works: the file and sequence devices close the handle, the maps close their file (the views made before stay valid), the file views unmap, `cache_wr_view` writes back and `buffered_writer` flushes; an adaptor does not close the device it refers to.

### Adaptors

They refer to the wrapped device and do not own it, and provide the capabilities of the wrapped device that survive the change (their members are constrained by the concepts of the wrapped device).

- `multiplex_device`: before each operation the device is moved to the own offset, afterwards the own offset advances by what was read or written. An operation that throws leaves the own offset unchanged. `is_eof` is not `const`: it moves the wrapped device.
- `shift_device`: the offset is the one of the device less `shift`, or 0 while the device has not reached `shift`; the first read, write or `is_eof` moves the device forward to `shift`. A device shorter than `shift` has size 0, and truncating to 0 makes it `shift` bytes long. A seek, truncation or view range that does not fit with `shift` added reports `errc::value_too_large` (views return an empty view).
- `sub_device`: needs a valid window with a known end (`is_valid_range(section) && section.end != unknown_offset`) and keeps an own offset, which may lie beyond the end (nothing is read there). A write past the end stores what fits and then reports `errc::no_space_on_device`. A view range beyond the window reports `errc::invalid_argument`; an unknown end is the end of the window. `truncate` accepts only the size of the window. If the device is shorter than the window, reads return less. Windows may overlap and share a device. `is_eof` is true at the end of the window and also where a shorter device ends (it asks the size of the device, if it has one). A write stores what the device takes; `no_space_on_device` is reported only if the window, not the device, is full.
- `counting_device`: counts the bytes read and written, and so gives the offset (`start` plus the bytes) to a device that has none; a reader that cannot seek gets `seek_forward` by reading and dropping. `shift_device` over it hides the header of a stream.
- `stream_only`: hides the views of a device and keeps the rest, so that a device that is a stream and a map at once (a memory device, a file device) is used as a stream: `copy` prefers the views, and this is the way to have it go through the scratch buffer.
- `limit_reader`, `limit_writer`: transfer at most `n` bytes. After that the reader's data ends, and the writer reports `errc::no_space_on_device`. `remaining` tells what is left. They show the `offset` of the wrapped device, and have no seek, which would break the count. `counting_device` passes `truncate`, which does not change the offset.
- `buffered_reader`, `buffered_writer` (`io/buffered.hpp`): a buffer of 64 KiB by default, which is not copied or moved. The reader serves small reads from the buffer, has `peek` and `consume`, and lets a read as large as the buffer go to the device; the offset is that of what the user took, and a seek inside the buffer does not touch the device. The writer collects, writes when the buffer is full, on `flush`, `sync`, a seek and on `close` or in the destructor, which drops a failure. Reading and writing at once needs two adaptors.

The views of `shift_device` and `sub_device` are the views of the wrapped device, and an adaptor that reports an error itself returns an empty view, so the view type must be default constructible.

### Algorithms

`copy` and `copy_n` (`io/algorithm.hpp`) copy from the begin of the source to the begin of the destination until the source has no more data or the destination cannot take more (an error); they take no range, as a part of a device is made by a `sub_device` or a view. The source is a `read_map` (from offset 0) or, if it is not one, a `reader` (from where it is); the destination a `write_map` or, if it is not one, a `writer`, so `copy` is a matrix of four, and a device that has both interfaces is used through its views, which saves a copy of the bytes. `copy_n` and the versions with a scratch buffer are for readers and writers only. They return the bytes copied, and an error comes in `ec` with what was copied before it. Between a reader and a writer the data goes through a scratch buffer, 32 KiB on the stack by default or one given by the caller; with a map on a side the data goes in parts of 1 MiB through the views, and a map on both sides copies from view to view. A source map that does not know its size is `errc::invalid_argument`. A destination map grows to the end of the data if it can, and is cut back to it, but not below its former size, if the last view made it longer and it can be truncated.

## Not yet migrated

Nothing of ape is left to migrate. Not yet written: a type erased device (like iref of nix), the multi thread adaptors (`mt_reader`, `mt_multiplex_reader`), and the devices of sockets of Windows (see [file devices](file-devices.md)).
