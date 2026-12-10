"""Bounded MSBuild arguments for the standalone Windows SDK recipes."""

import os


def msbuild_arguments():
    value = os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL", str(os.cpu_count() or 1))
    if not value.isascii() or not value.isdecimal() or int(value) < 1:
        raise ValueError("CMAKE_BUILD_PARALLEL_LEVEL must be a positive job count")
    jobs = str(int(value))
    return ["--parallel", jobs, "--", "/p:UseMultiToolTask=true",
            "/p:EnforceProcessCountAcrossBuilds=true", "/p:CL_MPCount=" + jobs]
