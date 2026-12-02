/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef ARCHIVEFS_ALIAS_PATH_H
#define ARCHIVEFS_ALIAS_PATH_H

#ifdef ARCHIVEFS_KERNEL
typedef USHORT ArchiveFsChar;
#else
#include <stddef.h>
#include <stdint.h>
typedef uint16_t ArchiveFsChar;
#endif

/*
 * Pure UTF-16 name handling shared by the kernel filter and its tests.
 * The input is a MUP-relative file object name, not a Win32 path.
 * No allocation, I/O, locale-dependent comparison or string terminator is needed.
 */
typedef enum ArchiveFsAliasResult {
    ArchiveFsAliasUnrelated,
    ArchiveFsAliasInvalid,
    ArchiveFsAliasMatched
} ArchiveFsAliasResult;

typedef struct ArchiveFsAlias {
    size_t host_begin;
    size_t host_length;
    size_t share_begin;
    size_t target_length;
    int namespace_root;
    int writable_namespace;
} ArchiveFsAlias;

static inline ArchiveFsChar ArchiveFsLower(ArchiveFsChar ch)
{
    return (ch >= 'A' && ch <= 'Z') ? (ArchiveFsChar)(ch + ('a' - 'A')) : ch;
}

static inline int ArchiveFsAsciiEqual(const ArchiveFsChar *s, size_t n, const char *literal)
{
    size_t i;
    for (i = 0; i < n; ++i) {
        if (!literal[i] || ArchiveFsLower(s[i]) != (ArchiveFsChar)(unsigned char)literal[i])
            return 0;
    }
    return literal[n] == 0;
}

static inline int ArchiveFsHostValid(const ArchiveFsChar *s, size_t n)
{
    size_t i, label = 0;
    if (!n || n > 253 || s[0] == '.' || s[n - 1] == '.')
        return 0;
    /* The reserved namespace must not be used as a recursive source host. */
    if (n >= 4 && (ArchiveFsAsciiEqual(s, 4, "afr.") ||
                   ArchiveFsAsciiEqual(s, 4, "afw.")))
        return 0;
    for (i = 0; i < n; ++i) {
        ArchiveFsChar ch = ArchiveFsLower(s[i]);
        if (ch == '.') {
            if (!label || s[i - 1] == '-') return 0;
            label = 0;
        } else {
            if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
                  ch == '-' || ch == '_'))
                return 0;
            if (!label && ch == '-') return 0;
            if (++label > 63) return 0;
        }
    }
    return label && s[n - 1] != '-';
}

static inline int ArchiveFsPathValid(const ArchiveFsChar *s, size_t n)
{
    size_t i, begin = 0;
    for (i = 0; i <= n; ++i) {
        if (i == n || s[i] == '\\') {
            size_t end = i;
            if (end == begin) return i == n && i != 0;
            /* Win32 may normalize trailing dots/spaces. Reject such
             * components, including disguised traversal, before reparsing. */
            if (s[end - 1] == '.' || s[end - 1] == ' ' || end - begin > 255)
                return 0;
            begin = i + 1;
        } else {
            ArchiveFsChar ch = s[i];
            if (ch < 32 || ch == ':' || ch == '/' || ch == '*' ||
                ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
                return 0;
            if (ch >= 0xd800 && ch <= 0xdbff) {
                if (i + 1 >= n || s[i + 1] < 0xdc00 || s[i + 1] > 0xdfff)
                    return 0;
                ++i;
            } else if (ch >= 0xdc00 && ch <= 0xdfff) {
                return 0;
            }
        }
    }
    return 1;
}

#define ARCHIVEFS_ALIAS_TARGET "\\Device\\Mup\\afr$\\UNC\\"
#define ARCHIVEFS_ALIAS_TARGET_LENGTH (sizeof(ARCHIVEFS_ALIAS_TARGET) - 1u)
#define ARCHIVEFS_READ_NAMESPACE_ROOT "\\Device\\Mup\\afr$\\root"
#define ARCHIVEFS_WRITE_NAMESPACE_ROOT "\\Device\\Mup\\afw$\\root"

static inline ArchiveFsAliasResult ArchiveFsParseAlias(const ArchiveFsChar *name, size_t n,
                                                        int include_unqualified,
                                                        ArchiveFsAlias *result)
{
    size_t begin = 1, server_end, host_begin, host_end, share, total;
    int qualified;
    if (!name || !result || n < 5 || n > 32767 || name[0] != '\\')
        return ArchiveFsAliasUnrelated;
    if (n > 12 && ArchiveFsAsciiEqual(name, 12, "\\device\\mup\\"))
        begin = 12;
    {
        size_t end = n;
        if (end > begin && name[end - 1] == '\\') --end;
        int writable = ArchiveFsAsciiEqual(name + begin, end - begin, "afw$");
        if (writable || ArchiveFsAsciiEqual(name + begin, end - begin, "afr$")) {
            result->host_begin = result->host_length = result->share_begin = 0;
            result->target_length = writable ?
                sizeof(ARCHIVEFS_WRITE_NAMESPACE_ROOT) - 1u :
                sizeof(ARCHIVEFS_READ_NAMESPACE_ROOT) - 1u;
            result->namespace_root = 1;
            result->writable_namespace = writable;
            return ArchiveFsAliasMatched;
        }
    }
    if (n - begin < 4 || !ArchiveFsAsciiEqual(name + begin, 4, "afr."))
        return ArchiveFsAliasUnrelated;
    server_end = begin;
    while (server_end < n && name[server_end] != '\\') ++server_end;
    if (ArchiveFsAsciiEqual(name + begin, server_end - begin, "afr.localhost"))
        return ArchiveFsAliasUnrelated;
    host_begin = begin + 4;
    host_end = server_end;
    qualified = host_end - host_begin > 10 &&
        ArchiveFsAsciiEqual(name + host_end - 10, 10, ".localhost");
    if (qualified) host_end -= 10;
    else if (!include_unqualified) return ArchiveFsAliasUnrelated;
    if (!ArchiveFsHostValid(name + host_begin, host_end - host_begin) ||
        server_end == n || server_end + 1 == n)
        return ArchiveFsAliasInvalid;
    share = server_end + 1;
    if (!ArchiveFsPathValid(name + share, n - share))
        return ArchiveFsAliasInvalid;
    total = ARCHIVEFS_ALIAS_TARGET_LENGTH + (host_end - host_begin) + 1 + (n - share);
    if (total > 32767) return ArchiveFsAliasInvalid;
    result->host_begin = host_begin;
    result->host_length = host_end - host_begin;
    result->share_begin = share;
    result->target_length = total;
    result->namespace_root = 0;
    result->writable_namespace = 0;
    return ArchiveFsAliasMatched;
}

static inline void ArchiveFsMakeAlias(const ArchiveFsChar *name, size_t n,
                                      const ArchiveFsAlias *alias, ArchiveFsChar *target)
{
    size_t i, pos = 0;
    const char prefix[] = ARCHIVEFS_ALIAS_TARGET;
    const char read_root[] = ARCHIVEFS_READ_NAMESPACE_ROOT;
    const char write_root[] = ARCHIVEFS_WRITE_NAMESPACE_ROOT;
    if (alias->namespace_root) {
        if (alias->writable_namespace) {
            for (i = 0; i < sizeof(write_root) - 1; ++i) target[i] = (ArchiveFsChar)(unsigned char)write_root[i];
        } else {
            for (i = 0; i < sizeof(read_root) - 1; ++i) target[i] = (ArchiveFsChar)(unsigned char)read_root[i];
        }
        return;
    }
    for (i = 0; i < sizeof(prefix) - 1; ++i) target[pos++] = (ArchiveFsChar)(unsigned char)prefix[i];
    for (i = 0; i < alias->host_length; ++i) target[pos++] = name[alias->host_begin + i];
    target[pos++] = '\\';
    for (i = alias->share_begin; i < n; ++i) target[pos++] = name[i];
}
#endif
