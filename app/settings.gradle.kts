import java.io.File
import java.util.Properties

val ghUser: String = System.getenv("GH_PACKAGES_USER")?.takeIf { it.isNotBlank() }
    ?: System.getenv("GITHUB_ACTOR")?.takeIf { it.isNotBlank() }
    ?: "mistersliva"
val ghToken: String = System.getenv("GH_PACKAGES_TOKEN")?.takeIf { it.isNotBlank() }
    ?: System.getenv("GITHUB_TOKEN")?.takeIf { it.isNotBlank() }
    ?: ""

pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}
dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
        maven("https://maven.pkg.github.com/tribalfs/oneui-design") {
            content { includeGroup("io.github.tribalfs") }
            credentials { username = ghUser; password = ghToken }
        }
        maven("https://maven.pkg.github.com/tribalfs/sesl-androidx") {
            content { includeGroupByRegex("sesl[.]androidx[.].*") }
            credentials { username = ghUser; password = ghToken }
        }
        maven("https://maven.pkg.github.com/tribalfs/sesl-material-components-android") {
            content { includeGroup("sesl.com.google.android.material") }
            credentials { username = ghUser; password = ghToken }
        }
    }
}
rootProject.name = "OneWin10"
