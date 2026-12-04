PYTHON ?= python3

test:
	$(PYTHON) -W error -m unittest tools/pacfix/test_pacfix.py tools/test_dtb_to_memorymap.py scripts/test_pack_ramroot.py
	$(MAKE) -C kernel/a76emu test
	$(PYTHON) -c "import tomllib; tomllib.load(open('board/hanoip.toml','rb')); print('board/hanoip.toml: valid TOML')"

clean:
	$(MAKE) -C kernel/a76emu clean
	find . -name __pycache__ -type d -prune -exec rm -rf {} +

.PHONY: test clean
