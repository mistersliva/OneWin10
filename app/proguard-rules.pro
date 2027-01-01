# Keep standalone SurfaceFlinger takeover entrypoint invoked by app_process64 as root
-keep class run.w10m.app.OneWin10TakeoverHost {
    public static void main(java.lang.String[]);
}
-keepclassmembers class run.w10m.app.Native {
    public static native <methods>;
}
-keepclassmembers class run.w10m.app.Speaker {
    public static native <methods>;
}
