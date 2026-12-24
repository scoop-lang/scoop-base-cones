int scoop_platform_operating_system(void) {
#if defined(_WIN32)
    return 2;
#elif defined(__APPLE__)
    return 0;
#elif defined(SCOOP_TARGET_OS_HMOS) || defined(__OHOS__)
    return 3;
#elif defined(SCOOP_TARGET_OS_ANDROID) || defined(__ANDROID__)
    return 4;
#else
    return 1;
#endif
}

int scoop_platform_architecture(void) {
#if defined(__aarch64__) || defined(_M_ARM64)
    return 0;
#elif defined(__arm__)
    return 2;
#else
    return 1;
#endif
}
