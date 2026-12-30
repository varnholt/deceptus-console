#ifndef DECEPTUS_SMD_STDDEF_H
#define DECEPTUS_SMD_STDDEF_H

/* sgdk's compiler comes without a standard stddef header; the song player's layout needs offsetof. */
#define offsetof(type, member) __builtin_offsetof(type, member)

#endif
