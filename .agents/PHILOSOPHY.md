# Object Oriented Operating System - OOOS

1. The operating system kernal and userspace is to be written in C++20. 
   Google Code Style is to be used as the default code style https://google.github.io/styleguide/cppguide.html
   Everything is to be covered by automatic unit and integration tests as much as possible.
   In particular, COM1 logging is to be used as the standard means of debugging.

2. Every entity—process, file, device, and so on—is represented as an object
   with fields and identity and can participate in message exchange. A
   persisted file or folder record is passive data; it does not imply a
   process, thread, endpoint, or mailbox. Shared process code implements
   operations for records of each kind.

3. Messages are strings of bytes.

4. Receiving a message or having your message received constitute an event. Processes can poll for events without locking,
   or wait on them and sleep until something happens.

5. Number of distinct systemcalls is minimized. The message systemcalls are
   sending, receiving, polling, and waiting. Yield, close, exit, and general
   process, memory, and timer primitives are also allowed as separate
   systemcalls. Prefer a new message protocol over a syscall for service-
   specific behavior. `ReceiveWithSender` is a receive variant that exposes
   trusted kernel sender metadata to services that enforce ownership; sender
   identity stays outside message bytes. `OpenSendHandleWithOwner` returns
   owner metadata for a public endpoint after the usual access check.
   `ProcessCreate` accepts caller-provided ELF bytes, creates only a ring-3
   child, and leaves file lookup and reading to userspace services.
   `SleepMilliseconds` provides a bounded timer wait without requiring a
   process to busy-loop.

Example: to create a file inside folder process sends special message to the folder,
first indicating the ID of request kind, then length of the folder name, then the name.
After that the process waits for reponse and reads it. If sucessful, it contains only one zero byte.
If not, it contains 0xFF and then the error message length, then the error message.

6. Processes run at userspace access level by default. Services, modules, and
   drivers run as ring-3 processes and request privileged hardware operations
   from the kernel through per-device capability handles and kernel-mediated
   requests. Ring-0 processes are reserved
   for kernel-created work; no ring-0 driver exception is currently planned.
   Thus, exokernel architecture is enforced.

Example: for each filesystem kind there's a driver process that knows how to parse this filesystem.
When, a userspace sends request for mounting a new drive (the request is sent to a folder where mount is to take place,
thus there's a VFS tree which allows to mount many real file systems), the request is translated into queries to the specific FS driver.

Example: applications send text requests to the virtual terminal service. The
terminal owns text layout and sends bounded cell updates to the VGA service.
The VGA service uses the existing message syscall to ask the kernel to
initialize text mode and to perform privileged cell and cursor operations
through its private display capability. Do not add a dedicated syscall for
each device operation.

Keyboard input follows the same separation. A concrete device driver such as
the PS/2 driver runs in ring 3 and reports physical key transitions to one
logical keyboard service. That service loads layout data through VFS and
translates transitions into key events; VTerm and window services consume
those events. The kernel routes IRQs and bounds hardware capabilities, but
does not interpret scan codes or layouts. The basic QWERTY layout is boot data
in EROFS; other layouts are regular filesystem data.

   Exokernel separation is a requirement: device drivers and optional kernel
   services that are not part of the small kernel mechanism are separate kernel
   modules, never compiled into the kernel implementation. Modules live in
   `module/`, are built as ELF or PE executables, and are loaded by the kernel
   from a filesystem. When a service or driver moves to ring 3, its process
   implementation source moves out of `kernel/` and into `module/`. Shared
   serialization, wire primitives, and abstract-general object logic belong in
   `core/`; reusable ELF64 and EROFS parsers are intended to live there too,
   with kernel boot and memory adapters remaining in `kernel/`. Essential modules are stored in EROFS; optional modules
   may be stored on another mounted filesystem.

   Current bootstrap implementations are compiled into the kernel because
   they must run before executable files can be loaded. Their intended service
   boundary is still a ring-3 process; these implementations are transitional
   and must move behind the module loader. Boot mounts the minimal read-only
   EROFS image at `/erofs` through the VFS before other filesystem mounts. The
   in-memory dictionary filesystem prototype is kept only for host tests; the
   real native filesystem remains a module.

7. All mounted drives are to be organized into a VFS.

   EROFS (Essential Read-Only Filesystem) is an OOOS boot subsystem and the
   first filesystem mounted in the VFS. It uses an OOOS-defined minimal
   read-only format, not the Linux EROFS format. It contains essential boot
   modules and their dependencies. The kernel loader reads essential modules directly from embedded EROFS. The
   ring-3 EROFS service uses the private kernel read capability and registers
   as a filesystem process. The ring-3 VFS owns global folder IDs and mounts
   EROFS through the filesystem service protocol before other filesystems.

8. From the point of view of its fields an object is JSON-like dictionary (binary encoded).
   That is, either an integer, or string, or a list of objects, or a hash-map (with string) keys of objects.
   Generic value and container storage is allocated by the owning runtime; core
   codecs do not impose tiny fixed arrays on object fields.

9. Public fields of an object are visible to every process.
   Private fields are visible to the object itself, if it is a process, and to kernel access level object processes.

10. Objects have parents except for the main kernel thread which is the root of object hierarchy tree.

11. Fields can be changed by the object itself, if the object is a process, and by every process and is a parent of the object.
    That is unless the field has been marked as immutable.

Example: file contents and size are mutable fields, driver's type - an immutable one.

12. If a process has kernel access level, then its parent has it too.

13. In higher level applications and utilities, JSON-like binary format is used in messaging on top of simply sending raw bytes.

14. Sending messages channels are to be buffered sufficiently well as to allows to swift exchange.

15. Basic synchronizations primitives as objects should be accessible to allow for coordination between processes.

16. The native filesystem is OOFS (Object Oriented File System), a durable
    dictionary/object format with a small redo journal. One ring-3 VFS process
    receives application filesystem requests; one OOFS process serves all
    native volumes. Persisted folders/files never create processes or
    endpoints. Compatibility filesystems represent foreign file contents as
    one byte-string field. The detailed v1 layout and transaction rules are in
    `docs/protocols/oofs.md`. The ring-3 service implements reads,
    create/write/resize, VFS mutation routing, and redo recovery. Extent
    descriptors and per-mutation bitmap images come from `core::Allocator`
    and are freed after each request. The fixed redo journal admits at most 14
    distinct metadata images; larger mutations return `TransactionTooLarge`.
    Extent leaves split with separator propagation, including internal and
    root splits; split pages and ancestors are journaled with the mutation.
    Removal unlinks empty leaves, updates separators, permits sparse nonempty
    leaves without redistribution, and collapses unary roots. Every resulting
    page and bitmap change is committed with the object and directory update.
    The fixed 14-image journal bound still rejects oversized mutations, and
    Object, directory, extent, and bitmap-index leaves and full parents split
    with the same propagation rule; each allocated page is committed with its
    bitmap update and root change.
    `oofs format` seeds group 0; `format-eager` initializes all groups. A
    mutation can create one missing group
    and journal its bitmap and index pages with file metadata. A mutation that
    needs another new group exceeds the current staging bound. OOFS has no
    build-time fixed file-count limit.
    The block-service endpoint is trusted only through a private kernel
    binding that includes its verified owner and the identity of the assigned
    device capability. VFS requires this binding for native mounts; discovery
    names and numeric endpoint IDs grant no hardware authority.

17. Store each file object's access grants in its managed `oo.permissions`
    metadata field. Each object also has an immutable `oo.owner` user ID.
    The owner or a process whose user and process token sets both satisfy the
    strongest configured token may update permissions through a dedicated,
    revision-checked operation. Ordinary field writes cannot change owner or
    permission metadata. VFS takes the creator's owner ID from trusted kernel
    credentials and persists it atomically with OOFS object creation.

18. There is to be modular window system based on message exchange and events.
    Instead of desktop or desktops tiling is to be used.

19. ELF is to be used as main executable format, PE (EXE) - as secondary.

20. Moderate POSIX compatibily is desirable, but not stricly necessary.
    It is to be implemented as a C/C++ wrapper on top of the native API.

21. Some WinAPI compatibily is desirable, but not strictly necessary.

22. Kernel modules and device drivers belong under `module/`. Userspace
    application source belongs under `userspace/`. Modules and applications
    use the executable formats and loading rules defined by the architecture.

23. The future tiling window manager supports terminal-emulator and graphical
    windows. Creating a terminal window starts a shell in that window.

24. Services are message servers. A service owns a listening endpoint. Clients
    find a service by name through the ring-3 discovery service and its
    message protocol, like DNS. The service handles many client
    requests where it can, through polling or asynchronous concurrency. Threads
    and subprocesses may come later.

25. The VFS is one ring-3 service process. It owns the folder namespace and
    mount-point data and routes requests to filesystem drivers. There is one
    ring-3 process per filesystem type, such as FAT32 or ext2; each driver can
    serve multiple mounts. A mount request identifies the filesystem driver
    and carries its parameters, such as a disk partition. The kernel keeps
    only the EROFS access needed to load boot modules. The kernel delivers
    process-exit events to VFS through a private endpoint so sender-owned
    filesystem tokens can be reclaimed. Discovery and the VFS namespace
    service now run as ring-3 processes; the legacy kernel folder
    and file services remain transitional until filesystem message routing is
    complete. Services run as ring-3
    processes and request hardware access from the kernel. The VFS uses
    POSIX-style paths and mount-aware routing; persistence comes from mounted
    filesystem drivers.

26. The kernel boot service manager starts bootstrap services and other kernel
    services. A service may be marked `ensure_alive`. The manager restarts it
    with exponential backoff capped at 15 seconds. A service without
    `ensure_alive` is disabled when it fails or exits. Error, event, and
    restart logging through a journal and dmesg is a long-term goal.

27. Services, modules, and drivers run as ring-3 processes with their own
    address spaces. The kernel grants per-device capability handles and
    validates and performs the privileged operations allowed by each handle.
    No ring-0 driver launch
    exception is currently planned.

28. Loaded modules call kernel mechanisms only through syscalls and
    kernel-mediated requests. They do not link against kernel symbols or
    receive kernel function pointers. Registering a module as a service uses a
    syscall that manages its listening endpoint. A ring-3 process may create a
    ring-3 child from ELF bytes it obtained through VFS; the kernel validates
    and maps the image but does not access a filesystem for ordinary launches.

29. Version 1 modules use static little-endian x86-64 ELF64 `ET_EXEC` images.
    Their entry point receives startup-info version 2 in `RDI`, or version 3
    when the kernel binds a trusted peer process. C applications use version 4
    for bounded arguments and environment data. Syscall 7 receives a u32 exit
    status in `RDI`; private process-exit events carry that status. Dynamic
    linking, relocations, and writable-executable segments are outside the
    initial module ABI.

30. Each userspace process owns a contiguous heap range in its address space.
    It requests page-rounded growth from the kernel when its allocator needs
    more space. Allocation policy lives in the userspace runtime and uses the
    shared `core/` allocator. The initial C library surface includes
    `malloc`, `calloc`, `realloc`, `free`, `qsort`, and `bsearch`; broader
    cstdlib and POSIX compatibility remain a long-term porting goal.

31. Persistent filesystem IDs are local to one mounted volume and never serve
    as application authority. VFS gives applications opaque IDs in its own
    namespace, while filesystem drivers own record revisions and durable
    transaction state. Typed field values use the shared `core/` encoding.

32. VFS selects a filesystem protocol only from a kernel-issued binding of
    service endpoint, verified owner, and protocol version. Discovery names
    and numeric endpoint IDs alone do not grant mount authority or establish
    which wire protocol a driver implements. The kernel assigns the version
    at module launch and sends VFS the verified binding as a private event.

33. Kernel-originated notifications use one typed event framework with
    explicit kernel-controlled subscriptions. An event subscription binds to
    a verified service endpoint owner; process exit and trusted filesystem
    binding availability share the envelope. Delivery is nonblocking and
    bounded, and services must be able to reconcile state after a missed event.

34. There three basic kinds of permissions: READ, WRITE and EXECUTE.
    Other kinds of permissions can be added if necessary.
    There are such basic kinds of resources: MEMORY (how much memory can be allocated),
    PROCESS (how many processes can be spawned), CPU (how much of the compute share can be used),
    STORAGE (how much of permanent storage can be occuped) and so on.
    This list is by no means exhaustive.

35. For files their semantics is as expected. For directories it is as follows. READ refers to enumerating contents of a folder. WRITE is deleting files from a folder,
    adding new files and so on. EXECUTE means entering the folder. For services: READ = receive responses from the service, WRITE = send requests to the service,
    EXECUTE = change service configuration.

36. There are permission tokens. They forms a partially ordered set. There is unique strongest token (the upper bound) such that it is stronger or equal to every token.
    There is unique weakest token (the lower bound) such that every token is stronger to equal to it.

37. Each user can hold some tokens. No user holds zero tokens. By default, each user holds the unique weakest token. The superuser holds the unique strongest tokens.
    If a user has two tokens T_1 and T_2 such that T_1 is stronger than or equal to T_2, then token T_2 is droped. This allows user's token list to be as short as possible.
    Such drop does not change effective user's permissions.
    The same with process permission token lists.

38. Each file, directory and service has a list of permission tokens for each kind of permissions.
    User that holds any of the tokens specified in the list has the named permission.
    Process that holds any of the tokens specified in the list has the named permission.
    Process can actually exercise the permission if it has it and it is run under a user who has the permission.
    For filesystem objects, these lists are metadata on the object itself, represented by the managed `oo.permissions` field.

39. For each resource the kernel resource usage table speficies how much each token allows of this resource to use.
    If a user holds some tokens in the list of a resource, their allowed resource is the largest value among those that are prescribed for tokens by the list.
    The unique weakest token should be always present in each resource share list to set smallest guaranteed resource share.
    The unique strongest token should be always present in each resource share list to set the largest possible resource share (the effective infinity).
    Same with process holding some tokens.
    Process's effective resource share is determined as the *smallest* value of two: of its share and its user share (the user which process is running under).

40. If a user holds a token, all weaker tokens are also automatically held by the user. Same with processes.

41. Kernel resource table resource share list should always be monotonic maps from the permission tokens partially ordered set into the ordered set of non-negative integers.

42. Users form a root tree with one immutable parent per user. User IDs are
    monotonic persistent u64 values and are never reused; the boot image
    contains the precreated superuser with ID 1 and no parent. Each of a
    user's tokens must be dominated by some token its parent holds. The
    superuser is the root exception. Processes also form a parent tree, and
    each child's process tokens must be dominated by tokens held by its parent.

43. Each user should have their password, home directory and shell specified upon creation. That does not apply to the superuser.
    Superuser is never created explicitly, but precreated by installer or inbuilt into the (bootable) image.

44. Token to resource permission table should be given by configuration.

45. User and process credentials are trusted kernel state. Applications cannot
    name their own identity or submit token lists. The kernel sends VFS a
    private launch-time credential snapshot bound to the sender process ID;
    VFS removes it when the kernel reports that process has exited. A process
    retains its launch-time user-token snapshot for its lifetime.
    Service permission semantics of tokens is initially given by the configuration, but while system is running, is stored in service processes' metadata.
    File and directory permissions are held in the VFS node's metadata (stored on disk in this or that way depending on the concrete filesystem).

46. All configuration is put inside /configuration directory.
    This is unless it's configuration of programs that are a part of Linux or Windows compatibility layer, that are ported from other OSes,
    because they can have their configuration in places dictated by the standards usual for those OSes.

47. Although Linux `sh` and Windows `CMD.EXE` availability is desired as a part of corresponding compatibility layers,
    neither of them is the main shell. Rather, main shell is simply the interactive (REPL) mode of OOPSL -- Object Oriented Programming Script Language.
    OOPSL is to be dynamically and strictly typed, support OOOS object format as key feature of its design.
    It is to be compiled into a stack-register mixed type virtual machine code. Native values of the VM are not bytes or words,
    but objects. Both parsing, virtual machine bytecode compilation and running the program and performed by single interpreted of OOPSL.
    They language is to have simple syntax reminiscent of C and Python. It is to be used-friendly and simple to used even if somewhat slow.
    It is have standard library that support natively all features of OOOS.

48. Whenever a virtual terminal or a terminal emulator is run under a user, the shell of this user is executed inside it,
    while endpoints that correspond to STDIN, STDOUT and STDERR are passed to the shell.

49. Static linking of libraries is prefered over dynamic whenever possible. This allows to avoid "dll hell". Larger sizes of executables are okay for modern computers.

50. User and permission configuration is public and stored under `/configuration`,
    using a writable OOFS mount seeded from embedded EROFS on first mount.
    EROFS is the trusted bootstrap source; once mounted, OOFS is the live
    source and existing files must never be replaced by the seed. Account
    records may store password hashes only; plaintext passwords are never
    persisted. Password hash selection must be specified before authentication
    is implemented. The account database is separate
    from `/configuration/permissions.oov` and is named
    `/configuration/users.oov`. Version 1 stores one ordered account list with
    a monotonic next ID; non-root records contain ID, parent, unique name,
    tokens, home, shell, and password hash. The root record has ID 1, no
    parent, and no home, shell, or password hash.

51. Until a resource has explicit persisted grants, its initial grant is the
    configured weakest token. Directory EXECUTE is required for each directory
    crossed during lookup or traversal. Directory READ is required to enumerate
    its contents; file READ is required for file contents. Mutations require
    WRITE on the containing directory and the target operation's applicable
    policy. Both the process and its attached user must satisfy each grant.
