.PHONY: setup build test manager updater deploy-manager package clean
setup:
	python3 scripts/manage.py setup
build:
	python3 scripts/manage.py build
test:
	python3 scripts/manage.py test
manager updater:
	python3 scripts/build_updater.py
deploy-manager: manager
	python3 scripts/deploy_manager.py
package:
	python3 scripts/package.py
clean:
	python3 scripts/manage.py clean
