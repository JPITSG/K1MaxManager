.PHONY: setup build test updater package clean
setup:
	python3 scripts/manage.py setup
build:
	python3 scripts/manage.py build
test:
	python3 scripts/manage.py test
updater:
	python3 scripts/build_updater.py
package:
	python3 scripts/package.py
clean:
	python3 scripts/manage.py clean
