#include "app/config.hpp"

#include <jni.h>

extern "C" JNIEXPORT jint JNICALL Java_org_zaps166_NFSIISE_NFSIISE_nativeToggleWidescreen(JNIEnv*, jclass)
{
    return static_cast<jint>(nfs::app::toggleWidescreenDisplayMode());
}
