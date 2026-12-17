"""External script methods should see the host GUI across model reloads."""

import pytest


@pytest.mark.gui
def test_extpy_browser_reload(browser, models_dir):
	if not list((models_dir / "johnpye/extpy").glob("*extpy_ascend.*")):
		pytest.skip("extpy is not built")
	for i in range(2):
		browser.library.load(str(models_dir / "johnpye/extpy/extpytest.a4c"))
		import extpy
		assert extpy.getbrowser() is browser
		# on_load runs the Python method and reports a note through the GUI.
		sim = browser.library.findType("extpytest").getSimulation("extpy_%d" % i, True)
		assert float(sim.getModel().x_2) == 2
		del sim
		browser.library.clear()
