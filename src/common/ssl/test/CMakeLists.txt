# Copyright (c) 2026 vesoft inc. All rights reserved.
#
# This source code is licensed under Apache 2.0 License.

nebula_add_test(
    NAME
        meta_rpc_tls_test
    SOURCES
        MetaRpcTLSTest.cpp
    OBJECTS
        $<TARGET_OBJECTS:ssl_obj>
        $<TARGET_OBJECTS:base_obj>
    LIBRARIES
        ${THRIFT_LIBRARIES}
        wangle
        gtest
)
