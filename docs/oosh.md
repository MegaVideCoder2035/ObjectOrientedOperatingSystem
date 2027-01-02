# OOSH, the Object Oriented Shell

OOSH is the planned interactive shell and scripting language for OOOS.
The interpreter runs as a ring-3 application in `userspace/`. A terminal
session reads one complete form at a time. A script supplies forms from a
file. Both use the same parser, evaluator, command definitions and diagnostics.

The interpreter supplies language primitives and a narrow bridge to OOOS.
The standard library implements commands in OOSH. Adding a command should
require writing a function or macro, without rebuilding the interpreter or
installing another executable.

## A first session

These examples illustrate the proposed syntax. The first two lines call
the same library function. Only the first prints a listing immediately.

```oosh
ls /boot
let files = ls("/boot")
for file in files {
    echo $file.name
}

fn names(entries) {
    return map(entries, fn(entry) { return entry.name })
}
ls /boot | names | sort
dir /boot | names | sort
```

`ls` and `dir` return typed directory entries. Both pipelines sort names
without parsing columns or losing spaces in a filename. Each stage passes
its result as the first argument of the next call. A list stays one list.
For example, `ls /boot | names | sort` means `sort(names(ls("/boot")))`.
Evaluate stages once, left to right. A failure skips the remaining stages.
Iterate paged listings for large directories and report allocation failure
when a collecting operation such as sorting cannot fit.

Only the final unconsumed command result goes to the display formatter.
Suppress null results. A script can use the same command lines for output.
Keep diagnostics separate. Use explicit library conversions for text, bytes
and serialized objects at file or process boundaries. Redirection of text or
bytes must preserve its defined encoding. Reject an ambiguous object write
until the caller chooses a representation.

## Language core

Read a complete form, expand macros, then evaluate. A newline ends a form
outside open delimiters and quotes unless a pipeline needs its next stage.
The REPL prompts for more input on incomplete forms. End of script there
is a syntax error. Keep source locations through expansion so errors point
to both the invocation and the failing definition.

| Form | Meaning |
| --- | --- |
| `echo hello "two words" $file.name` | Command position accepts literal words, quoted strings and explicit variable or field references. Each contributes one argument. |
| `echo(file.name, 3)` | Adjacent parentheses select expression syntax. Names are bindings, literals retain their types and arguments evaluate left to right. |
| `let count = 0`, `count = count + 1` | Bind in the current lexical scope or update the nearest existing binding. An unbound assignment is an error. |
| `[1, 2]`, `{"name": "maps"}`, `items[0]`, `item.name` | Construct and inspect lists and maps. Field syntax selects a string key. |
| `if condition { ... } else { ... }`, `while condition { ... }`, `for x in xs { ... }` | Branch and iterate with block scope. Conditions require Booleans. |
| `fn f(x) { return x }` | Functions capture their lexical bindings. A procedure that falls through returns null. |
| `try { ... } catch err { ... }`, `throw err` | Catch or propagate an error with an operation, status and source location. |

Types belong to values. For example, `echo 3` passes a string and
`echo(3)` passes an integer. Use expression calls for computed arguments.
Keep expanded values intact, even if they contain spaces, pipes or quotes.
Never parse a substituted string as another command line. Report invalid
types, integer overflow and missing fields explicitly. An uncaught error
stops the script with failure or returns the REPL to its prompt. Earlier
completed effects remain visible.

### Macros

A macro is an OOSH function over unevaluated syntax. For example, a library
can define conditional execution without eagerly evaluating the second
argument.

```oosh
macro unless(test, action) {
    return quote {
        let skip = unquote(test)
        if !skip { unquote(action) }
    }
}
let skip = "copied"
unless(false, echo(skip))
```

This prints `copied`. The introduced local has a fresh identity. Spliced
syntax keeps its caller bindings and free names in the template retain their
definition context. Quote constructs syntax and unquote inserts syntax.
The macro evaluates its test exactly once in the generated code. Expand
forms in source order, making definitions available to subsequent forms.
Bound expansion depth, generated nodes and evaluation work during expansion.
Report recursive expansion with its call chain. Macros have no extra authority.

## Startup and configuration

The following paths illustrate packaging. The account's configured shell
names the interpreter ELF. An invocation without a script starts the REPL.
`oosh script.oosh arg` supplies the script with an argument list. Use
`--profile` to opt a script into the same personal setup as a REPL.

1. Install native primitives in a private interpreter instance. Read one
   system-wide source file, for example `/system/oosh/stdlib.oosh`, through
   VFS. Load it on every start before any user code. Fail startup with a
   diagnostic if it cannot be trusted, read or evaluated. Never search PATH
   or the current directory for a replacement.
2. Keep the loaded library bindings read-only. Each interpreter has its own
   evaluated copy. A superuser update affects new invocations. Publish a
   complete revision and reject a load that spans different revisions.
3. For interactive or explicitly opted-in use, read one optional OOSH file
   for the verified session user, for example `<home>/.ooshrc`. Root has no
   home in the account format, so use a dedicated root-owned path such as
   `/configuration/root.oosh`. Never select privileged startup code using
   caller-provided environment variables. A missing file means defaults.
   Report other load errors. Provide `--no-profile` for recovery.
4. Evaluate personal definitions and options in a session scope above the
   library. Local names can shadow library names. Qualified library calls
   still reach the original definitions. Scripts start with fresh bindings
   and library defaults unless they opt in. Configuration is executable
   code with the session's authority.

An example personal file might contain the following definitions plus the
`unless` macro above.

```oosh
option("prompt", "maps> ")
option("path", ["/programs", "/tools"])
fn bootfiles() { return ls("/boot") }
```

**Deployment gate.** Only the superuser may modify the global library.
Protect its contents, owner, grants, parent entries and mount route against
replacement. The default weakest grant is insufficient. Protect personal
startup files and their paths against other users' writes as well. Require
trusted session identity and verified VFS enforcement before enabling these
loads on a multiuser system. Test with two users and a privileged session.

## Commands and compatibility

Resolve a command in lexical and session scope, then in the standard library,
then search the configured program directories in order. Search only for
unresolved command names. A failed function, denied candidate or invalid
executable is an error. An explicit executable path skips the search.
Do not implicitly add the working directory. Pass argument boundaries
directly to the child. Require explicit conversion of non-string arguments
and reject embedded zeroes. Expression calls resolve language bindings only.

Implement both families of commands in OOSH over the same native operations.
Use wrappers where options or presentation differ. These are initial targets.

| Task | Unix SH environment | DOS / CMD.EXE | Shared behavior |
| --- | --- | --- | --- |
| Navigate | `pwd`, `cd` | `cd`, `chdir` | Track a session directory and resolve relative paths. |
| List | `ls -a` | `dir /a` | Page through VFS entries, preserve typed results. |
| Display files | `cat` | `type` | Read ranges and explicitly render text. |
| Copy and move | `cp`, `mv` | `copy`, `move`, `ren` | Copy contents or request a same-volume move. |
| Create and remove | `mkdir`, `rmdir`, `rm` | `md`, `rd`, `del` | Check options before issuing namespace changes. |
| Session | `echo`, `clear`, `exit` | `echo`, `cls`, `exit` | Use the same terminal and interpreter operations. |

Support quoted arguments, wildcard matching, redirection and common switches
in compatibility tests for both families. Preserve byte-exact VFS names.
Recognize switches in command context so an absolute OOOS path such as
`/boot` remains usable. Document unsupported flags and reject them before
any mutation. The compatibility target is familiar command use within
OOSH. Arbitrary SH scripts and CMD batch files have different grammars.

## Data and authority

The portable data types match the [core Value codec](protocols/value_serialization.md)
directly. They are null, Boolean, signed 64-bit integer, string, bytes, list
and string-keyed map. Keep bytes distinct from strings, including empty
values and embedded zeroes. Preserve map order and reject ambiguous duplicate
fields when constructing an object. Check the depth and size limits of the
destination protocol before sending. Keep decoded data alive as long as
the evaluator refers to it.

Keep full-width unsigned identifiers and revisions lossless even when they
exceed the signed integer range. Use the representation specified by the
destination protocol. File and transaction tokens, listing cursors, endpoint
handles and callable code are local resources. Reject attempts to serialize
them, including when nested inside a list or map. Never interpret data read
from a field or message as executable source automatically.

Close resources on normal return, error and early pipeline termination.
Track aliases so closing a handle invalidates all references to it. After
abort, discard invalidated VFS open tokens for that mount. Propagate stale
token errors to the caller.

## Native operations

| What a library author needs | How the interpreter provides it |
| --- | --- |
| Read a line, print or clear | Use [VTerm](protocols/virtual_terminal.md) through the userspace runtime. Accumulate continuation lines for incomplete forms. |
| Find and inspect files | Resolve paths through [VFS](protocols/vfs.md), page through List, and expose Open, Describe, Get and bounded range reads. |
| Change objects | Use the VFS mutation operations, including revision-checked Set and the separate managed permission operation. Preserve unsupported results on foreign filesystems. |
| Save related changes | Expose Begin, Commit, Abort and QuerySave, with explicit transaction tokens on staged operations. |
| Exchange messages | Use [discovery](protocols/service_discovery.md) and [native IPC](protocols/native_message_abi.md) for endpoint handles, send, receive with sender, poll and wait. |
| Start an application | Read ELF bytes through VFS, then call userspace `CreateProcess` with the image, argument vector and environment. |

OOFS operations follow the same public VFS route as other applications.
There is no direct OOFS syscall. Keep filesystem-local IDs, journal access
and device capabilities behind the services that own them. A listing is a
snapshot of data. A name, ID or copied metadata map grants no access.

For example, a library helper can keep a file open for one callback and
close it even if the callback throws. The driver checks the revision when
the write arrives.

```oosh
fn rename_title(path, title) {
    return with_open(path, fn(file) {
        let current = vfs.get(file, "title")
        return vfs.set(file, "title", current.revision, title)
    })
}
unless(false, rename_title("/work/atlas", "Coast survey"))
```

Here `title` is an existing ordinary field. Changing it leaves the directory
entry and file contents untouched. The helper returns the mutation result.

Use each service's actual wire codec. Generic serialized values work only
where the protocol accepts them. Preserve sender metadata separately from
message contents and validate the expected peer and request ID on replies.

Keep the revision returned by Get with its value. Pass that revision back
on Set and report a conflict to the caller without silently retrying.
For a same-volume save, retain the save ID across an uncertain commit.
QuerySave can return a fingerprint and outcome while a receipt survives.
Missing evidence leaves the outcome unknown. Never replay a mutation just
because its reply was lost.

The current `ProcessCreate` ABI reports creation and a child ID.
`Wait` in the message API waits on an endpoint. Foreground
child exit status, inherited streams and terminal handoff need separate
support before OOSH can offer job control.

## First demonstration

Boot a disk-loaded interpreter on the text terminal. Define a command at
the prompt, list a directory through both command families, and use a macro
to conditionally update a typed field. Run the equivalent script with and
without a profile. Verify the field after restart and show that a stale
update fails. Run the same session with a service reply containing the
wrong sender and verify rejection. Track implementation and integration
gates in the [development plan](../.agents/PLAN.md).
