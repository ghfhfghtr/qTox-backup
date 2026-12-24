import unittest
from release_policy import package_key, primary_key, require_upgrade, is_allowed_package_url

class AndroidReleasePolicyTest(unittest.TestCase):
    def setUp(self):
        self.old = {"latest":"2611.17", "build":"20261116233321", "releases":[{"platforms":{"android":{"versionCode":2026111701}}}]}
    def test_same_day_new_build_and_version_code(self):
        require_upgrade(self.old, "2611.17", "20261117033526", 2026111702)
        self.assertEqual(package_key("2611.17", "20261117033526"), "releases/builds/20261117033526/android/Android-qtox-v2611.17-arm64.apk")
        self.assertEqual(primary_key("2611.17", "20261117033526"), "releases/android/Android-qtox-v2611.17-arm64.apk")
    def test_reject_old_version_or_build_or_version_code(self):
        for version,build,code in [("2611.16","20261117033526",2026111702),("2611.17","20261116233321",2026111702),("2611.17","20261117033526",2026111701)]:
            with self.subTest(version=version,build=build,code=code), self.assertRaises(ValueError):
                require_upgrade(self.old,version,build,code)
    def test_only_requested_https_paths_are_allowed(self):
        version, build = "2611.17", "20261117033526"
        self.assertTrue(is_allowed_package_url("https://tox.ccwu.cc/" + primary_key(version,build),version,build))
        self.assertTrue(is_allowed_package_url("https://tox.ccwu.cc/" + package_key(version,build),version,build))
        self.assertFalse(is_allowed_package_url("https://tox.ccwu.cc/releases/android/builds/"+build+"/Android-qtox-v2611.17-arm64.apk",version,build))
        self.assertFalse(is_allowed_package_url("https://tox.ccwu.cc/"+package_key(version,build)+"?unexpected=1",version,build))
    def test_reject_invalid_path_inputs(self):
        for version,build in [("../x","20261117033526"),("2611.17","../x")]:
            with self.assertRaises(ValueError):package_key(version,build)

if __name__ == "__main__": unittest.main()
