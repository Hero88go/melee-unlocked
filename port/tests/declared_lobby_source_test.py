"""Run lobby source wiring checks; compiled fixtures stay in their own test targets."""
import importlib
import inspect
import unittest

MODULES = (
    "doubles_lobby_select_test", "doubles_partner_cycle_test", "friends_order_test",
    "yougame_ranked_fix_wiring_test", "links_flag_wiring_test", "yougame_release_wiring_test",
)
BUILD_CALLS = ("self.compile(", "compile_and_run(", "subprocess.run(", "compile_fixture(")


def load_tests(loader, tests, pattern):
    suite = unittest.TestSuite()
    for name in MODULES:
        module = importlib.import_module(name)
        for cls in vars(module).values():
            if not isinstance(cls, type) or not issubclass(cls, unittest.TestCase):
                continue
            for method in loader.getTestCaseNames(cls):
                source = inspect.getsource(getattr(cls, method))
                if not any(call in source for call in BUILD_CALLS):
                    suite.addTest(cls(method))
    return suite


if __name__ == "__main__":
    unittest.main()
