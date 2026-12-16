/*
 *  SPDX-FileCopyrightText: 2023 Dmitry Kazakov <dimula73@gmail.com>
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef KISSTATICINITIALIZER_H
#define KISSTATICINITIALIZER_H

#include <QtGlobal>

#ifndef CONCAT
#define CONCAT(a, b) CONCAT_IMPL(a, b)
#define CONCAT_IMPL(a, b) a ## b
#endif

#ifdef Q_OS_IOS
#include <vector>

inline std::vector<void (*)()> &kisDeferredStaticInitializers()
{
    static std::vector<void (*)()> s_initializers;
    return s_initializers;
}

inline void kisRunDeferredStaticInitializers()
{
    auto &list = kisDeferredStaticInitializers();
    // Copy and clear before running in case an initializer registers another
    std::vector<void (*)()> toRun;
    toRun.swap(list);
    for (void (*fn)() : toRun) {
        if (fn) {
            fn();
        }
    }
}

#define KIS_DECLARE_STATIC_INITIALIZER_IMPL(uniqueId)  \
    static void CONCAT(initializerFunc, uniqueId)(); \
\
    class CONCAT(InitializerStruct, uniqueId) \
    { \
        public: \
        CONCAT(InitializerStruct, uniqueId)(void (*initializer)()) { \
            kisDeferredStaticInitializers().push_back(initializer); \
        } \
    }; \
\
    static CONCAT(InitializerStruct, uniqueId) CONCAT(__initializerVariable, uniqueId)(&CONCAT(initializerFunc, uniqueId)); \
\
    void CONCAT(initializerFunc, uniqueId)()
#else
#define KIS_DECLARE_STATIC_INITIALIZER_IMPL(uniqueId)  \
    static void CONCAT(initializerFunc, uniqueId)(); \
\
    class CONCAT(InitializerStruct, uniqueId) \
    { \
        public: \
        CONCAT(InitializerStruct, uniqueId)(void (*initializer)()) { \
            initializer(); \
        } \
    }; \
\
    static CONCAT(InitializerStruct, uniqueId) CONCAT(__initializerVariable, uniqueId)(&CONCAT(initializerFunc, uniqueId)); \
\
    void CONCAT(initializerFunc, uniqueId)()
#endif

/**
 * Sometimes we need to declare a static object that performs some actions on Krita
 * loading, e.g. to register Qt's metatype for a Krita type. This macro helps with that:
 *
 * KIS_DECLARE_STATIC_INITIALIZER {
 *     qRegisterMetaType<KoResourceSP>("KoResourceSP");
 * }
 */

#define KIS_DECLARE_STATIC_INITIALIZER KIS_DECLARE_STATIC_INITIALIZER_IMPL(__COUNTER__)


#endif // KISSTATICINITIALIZER_H
