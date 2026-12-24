"""Android release identity rules shared by the publishing workflow."""
import re

def package_key(version, build):
    if not re.fullmatch(r"[0-9]{4}\.[0-9]{2}", version):
        raise ValueError("Invalid version")
    if not re.fullmatch(r"[0-9]{10,14}", build):
        raise ValueError("Invalid build")
    return f"releases/builds/{build}/android/Android-qtox-v{version}-arm64.apk"

def primary_key(version, build):
    package_key(version, build)
    return f"releases/android/Android-qtox-v{version}-arm64.apk"

def is_allowed_package_url(url, version, build):
    from urllib.parse import urlparse
    parsed = urlparse(url)
    return (parsed.scheme == "https" and parsed.netloc == "tox.ccwu.cc" and not parsed.query and not parsed.fragment
            and parsed.path in ("/" + primary_key(version, build), "/" + package_key(version, build)))

def require_upgrade(previous, version, build, version_code):
    package_key(version, build)
    if not isinstance(version_code, int) or version_code <= 0:
        raise ValueError("Invalid Android version code")
    if previous is None:
        return
    old_version = previous.get("latest", "")
    old_build = previous.get("build", "")
    package_key(old_version, old_build)
    old_code = previous["releases"][0]["platforms"]["android"]["versionCode"]
    if not isinstance(old_code, int) or version_code <= old_code:
        raise ValueError("Android version code must increase")
    old_parts = tuple(map(int, old_version.split(".")))
    new_parts = tuple(map(int, version.split(".")))
    if new_parts < old_parts or (new_parts == old_parts and int(build) <= int(old_build)):
        raise ValueError("Version and build must advance")
