"""Shared skip conditions for the docs pytest gate (v0.16.27 item 2).

The gate now runs on every face (NLANG_DOCS_TESTS, decoupled from the
mkdocs site build), but a handful of tests ARE site-pipeline
integration tests: they invoke real ``mkdocs build`` with the material
theme and the pymdownx superfences extensions — the pinned docs
environment's dependencies, which the non-Windows faces deliberately do
not install (that env is the one thing NLANG_BUILD_DOCS=OFF exists to
avoid). The honest state on those faces is a VISIBLE skip naming the
missing dependency, never a silent pass and never a red gate: the
condition probed is importability of the pipeline itself, not the host
platform — a face that later installs the pipeline earns the tests
back automatically.
"""
import pytest


def _importable(*names):
    try:
        for name in names:
            __import__(name)
        return True
    except ImportError:
        return False


#Site builds need mkdocs with the material theme (lang switch, footer
#version injection).
needs_site_env = pytest.mark.skipif(
    not _importable("mkdocs", "material"),
    reason="the mkdocs site build (pinned docs env: mkdocs-material) is "
           "not installed on this gate face")

#The highlight-hook tests additionally need the superfences extensions
#the repo's mkdocs.yml mounts.
needs_highlight_env = pytest.mark.skipif(
    not _importable("mkdocs", "pymdownx"),
    reason="the mkdocs site build (pinned docs env: pymdown-extensions) "
           "is not installed on this gate face")
