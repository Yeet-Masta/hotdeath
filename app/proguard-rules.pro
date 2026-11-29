# Keep Android components
-keep public class * extends android.app.Activity
-keep public class * extends android.app.Application
-keep public class * extends android.app.Service
-keep public class * extends android.content.BroadcastReceiver
-keep public class * extends android.content.ContentProvider
-keep public class * extends android.app.backup.BackupAgentHelper
-keep public class android.preference.Preference

# Fragments named only in XML (android:fragment on a preference, e.g. the
# Opponents settings page) are created by class name, so R8 must keep them
# and their no-argument constructors.
-keep public class * extends androidx.fragment.app.Fragment {
    public <init>();
}

# Keep native method declarations
-keepclasseswithmembers class * {
    native <methods>;
}

# Keep constructors used by Android views
-keepclasseswithmembers class * {
    public <init>(android.content.Context, android.util.AttributeSet);
}
-keepclasseswithmembers class * {
    public <init>(android.content.Context, android.util.AttributeSet, int);
}

# Keep enum methods
-keepclassmembers enum * {
    public static **[] values();
    public static ** valueOf(java.lang.String);
}

# Keep Parcelable implementations
-keep class * implements android.os.Parcelable {
  public static final android.os.Parcelable$Creator *;
}
