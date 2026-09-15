.PHONY: setup build test package clean
setup:
	python3 scripts/manage.py setup
build:
	python3 scripts/manage.py build
test:
	python3 scripts/manage.py test
package:
	python3 scripts/package.py
clean:
	python3 scripts/manage.py clean
