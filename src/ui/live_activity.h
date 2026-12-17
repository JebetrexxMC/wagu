#pragma once
// 5.02.87: the activity that is on screen now.
// AML's GetCurrentActivity() keeps the first activity it found. In the GTA III AML APKs that can be the setup screen
// (com.thirtyfoxmc.gta3aml.ObbSetup), which finishes right after it starts the game: the phone keyboard (chat) and
// the microphone permission prompt then went to a dead activity and never showed. MP_LiveActivity() returns AML's
// activity while it is alive, else the resumed (not paused, not finishing) one of ActivityThread.mActivities.
// Header only (static inline): one small cache per file that uses it.
#include <jni.h>
#include <mutex>

static inline bool MP_ActDead(JNIEnv* e, jobject a)
{
    if(!a) return true;
    jclass ac = e->FindClass("android/app/Activity");
    if(!ac) { e->ExceptionClear(); return false; }
    bool dead = false;
    jmethodID fin = e->GetMethodID(ac, "isFinishing", "()Z");
    if(fin) dead = e->CallBooleanMethod(a, fin);
    if(e->ExceptionCheck()) { e->ExceptionClear(); dead = false; }
    if(!dead)
    {
        jmethodID des = e->GetMethodID(ac, "isDestroyed", "()Z");
        if(des) dead = e->CallBooleanMethod(a, des);
        if(e->ExceptionCheck()) { e->ExceptionClear(); dead = false; }
    }
    if(e->ExceptionCheck()) e->ExceptionClear();
    e->DeleteLocalRef(ac);
    return dead;
}

static inline jobject MP_FindResumedActivity(JNIEnv* e)
{
    jobject best = nullptr, any = nullptr;
    jclass atc = e->FindClass("android/app/ActivityThread");
    if(!atc) { e->ExceptionClear(); return nullptr; }
    jmethodID cur = e->GetStaticMethodID(atc, "currentActivityThread", "()Landroid/app/ActivityThread;");
    jfieldID fAct = cur ? e->GetFieldID(atc, "mActivities", "Landroid/util/ArrayMap;") : nullptr;
    if(e->ExceptionCheck()) { e->ExceptionClear(); fAct = nullptr; }
    jobject at = fAct ? e->CallStaticObjectMethod(atc, cur) : nullptr;
    jobject map = at ? e->GetObjectField(at, fAct) : nullptr;
    if(e->ExceptionCheck()) { e->ExceptionClear(); map = nullptr; }
    if(map)
    {
        jclass mc = e->FindClass("android/util/ArrayMap");
        jmethodID size = mc ? e->GetMethodID(mc, "size", "()I") : nullptr;
        jmethodID valueAt = mc ? e->GetMethodID(mc, "valueAt", "(I)Ljava/lang/Object;") : nullptr;
        const int n = size && valueAt ? e->CallIntMethod(map, size) : 0;
        for(int i = 0; i < n && !best; ++i)
        {
            jobject rec = e->CallObjectMethod(map, valueAt, i);
            if(e->ExceptionCheck()) { e->ExceptionClear(); break; }
            if(!rec) continue;
            jclass rc = e->GetObjectClass(rec);
            jfieldID fa = e->GetFieldID(rc, "activity", "Landroid/app/Activity;");
            if(e->ExceptionCheck()) { e->ExceptionClear(); fa = nullptr; }
            jfieldID fp = e->GetFieldID(rc, "paused", "Z");
            if(e->ExceptionCheck()) { e->ExceptionClear(); fp = nullptr; }
            jobject a = fa ? e->GetObjectField(rec, fa) : nullptr;
            const bool paused = fp ? e->GetBooleanField(rec, fp) : false;
            if(a && !MP_ActDead(e, a))
            {
                if(!paused) best = a;
                else if(!any) any = a;
                else e->DeleteLocalRef(a);
            }
            else if(a) e->DeleteLocalRef(a);
            e->DeleteLocalRef(rc); e->DeleteLocalRef(rec);
        }
        if(mc) e->DeleteLocalRef(mc);
        e->DeleteLocalRef(map);
    }
    if(at) e->DeleteLocalRef(at);
    e->DeleteLocalRef(atc);
    if(best && any) e->DeleteLocalRef(any);
    return best ? best : any;   // local ref (or null)
}

// a global ref, cached while it stays alive; falls back to aml->GetCurrentActivity()
static inline jobject MP_LiveActivity(JNIEnv* e)
{
    static std::mutex mx;
    static jobject cached = nullptr;
    jobject amlAct = aml->GetCurrentActivity();
    if(!e) return amlAct;
    std::lock_guard<std::mutex> lk(mx);
    if(amlAct && !MP_ActDead(e, amlAct)) return amlAct;
    if(cached && !MP_ActDead(e, cached)) return cached;
    jobject a = MP_FindResumedActivity(e);
    if(a)
    {
        if(cached) e->DeleteGlobalRef(cached);
        cached = e->NewGlobalRef(a);
        e->DeleteLocalRef(a);
        return cached;
    }
    return amlAct;
}
