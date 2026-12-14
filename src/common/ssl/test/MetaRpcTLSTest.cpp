/* Copyright (c) 2026 vesoft inc. All rights reserved.
 *
 * This source code is licensed under Apache 2.0 License.
 */

#include <folly/File.h>
#include <folly/init/Init.h>
#include <folly/ssl/Init.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <sys/socket.h>
#include <thrift/lib/cpp2/server/ThriftServer.h>
#include <thrift/lib/cpp2/util/EmptyAsyncProcessor.h>
#include <thrift/lib/cpp2/util/ScopedServerInterfaceThread.h>

#include <cerrno>
#include <memory>

#include "common/base/Base.h"
#include "common/ssl/SSLConfig.h"

DECLARE_bool(require_meta_mtls);
DECLARE_string(cert_path);
DECLARE_string(key_path);
DECLARE_string(password_path);
DECLARE_string(ca_path);
DECLARE_string(ca_client_path);

namespace nebula {
namespace {

constexpr char kCert[] = NEBULA_STRINGIFY(NEBULA_HOME) "/tests/cert/test.2.crt";
constexpr char kKey[] = NEBULA_STRINGIFY(NEBULA_HOME) "/tests/cert/test.2.key";
constexpr char kPassword[] = NEBULA_STRINGIFY(NEBULA_HOME) "/tests/cert/test.2.password";

folly::File connectToLoopback(uint16_t port) {
  folly::File socket(::socket(AF_INET, SOCK_STREAM, 0), true);
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  timeval timeout{2, 0};
  if (socket.fd() < 0 ||
      ::setsockopt(socket.fd(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0 ||
      ::setsockopt(socket.fd(), SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0 ||
      ::connect(socket.fd(), reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
    ADD_FAILURE() << "Could not connect to the loopback test server";
    return {};
  }
  return socket;
}

void expectHandshake(uint16_t port, bool withClientCertificate) {
  gflags::FlagSaver flags;
  if (!withClientCertificate) {
    FLAGS_cert_path.clear();
    FLAGS_key_path.clear();
  }
  auto ctx = createSSLContext();
  auto socket = connectToLoopback(port);
  ASSERT_GE(socket.fd(), 0);
  std::unique_ptr<SSL, decltype(&SSL_free)> ssl(SSL_new(ctx->getSSLCtx()), SSL_free);
  ASSERT_NE(nullptr, ssl);
  // With TLS 1.2, SSL_connect observes the server's client-certificate decision.
  ASSERT_EQ(1, SSL_set_max_proto_version(ssl.get(), TLS1_2_VERSION));
  SSL_set_verify(ssl.get(), SSL_VERIFY_PEER, nullptr);
  ASSERT_EQ(1, SSL_set_fd(ssl.get(), socket.fd()));
  EXPECT_EQ(withClientCertificate, SSL_connect(ssl.get()) == 1);
}

}  // namespace

class MetaRpcTLSTest : public testing::Test {
 protected:
  void requireClientCertificate() {
    FLAGS_require_meta_mtls = true;
    FLAGS_enable_meta_ssl = true;
    FLAGS_cert_path = kCert;
    FLAGS_key_path = kKey;
    FLAGS_password_path = kPassword;
    FLAGS_ca_path = kCert;
    FLAGS_ca_client_path = kCert;
  }

  gflags::FlagSaver flags_;
  apache::thrift::ThriftServer server_;
};

TEST_F(MetaRpcTLSTest, AllowsLegacyConfiguration) {
  FLAGS_require_meta_mtls = false;
  FLAGS_enable_ssl = false;
  FLAGS_enable_meta_ssl = false;

  EXPECT_TRUE(configureMetaServerTLS(server_).ok());
  EXPECT_FALSE(server_.getSSLConfig().has_value());
}

TEST_F(MetaRpcTLSTest, RejectsMissingTLSConfiguration) {
  FLAGS_require_meta_mtls = true;
  FLAGS_enable_ssl = false;
  FLAGS_enable_meta_ssl = false;
  EXPECT_FALSE(configureMetaServerTLS(server_).ok());

  requireClientCertificate();
  FLAGS_ca_client_path.clear();
  EXPECT_FALSE(configureMetaServerTLS(server_).ok());
  EXPECT_FALSE(server_.getSSLConfig().has_value());
}

TEST_F(MetaRpcTLSTest, EnforcesClientVerification) {
  requireClientCertificate();
  server_.setSSLPolicy(apache::thrift::SSLPolicy::PERMITTED);
  server_.setAllowPlaintextOnLoopback(true);

  auto status = configureMetaServerTLS(server_);
  ASSERT_TRUE(status.ok()) << status;
  EXPECT_EQ(apache::thrift::SSLPolicy::REQUIRED, server_.getSSLPolicy());
  EXPECT_FALSE(server_.isPlaintextAllowedOnLoopback());
  ASSERT_TRUE(server_.getSSLConfig().has_value());

  auto config = server_.getSSLConfig()->getSnapshot();
  EXPECT_EQ(folly::SSLContext::VerifyClientCertificate::ALWAYS, config->clientVerification);
  EXPECT_EQ(FLAGS_ca_client_path, config->clientCAFile);
}

TEST_F(MetaRpcTLSTest, RejectsInvalidClientCA) {
  requireClientCertificate();
  FLAGS_ca_client_path = kKey;
  EXPECT_FALSE(configureMetaServerTLS(server_).ok());
  EXPECT_FALSE(server_.getSSLConfig().has_value());
}

TEST_F(MetaRpcTLSTest, OnlyTrustedClientsCanConnect) {
  requireClientCertificate();
  auto server = std::make_shared<apache::thrift::ThriftServer>();
  server->setAddress("127.0.0.1", 0);
  server->setNumIOWorkerThreads(1);
  server->setNumCPUWorkerThreads(1);
  server->setProcessorFactory(std::make_shared<apache::thrift::EmptyAsyncProcessorFactory>());
  auto status = configureMetaServerTLS(*server);
  ASSERT_TRUE(status.ok()) << status;

  apache::thrift::ScopedServerInterfaceThread running(server);
  auto port = running.getPort();
  expectHandshake(port, true);
  expectHandshake(port, false);

  auto plaintext = connectToLoopback(port);
  ASSERT_GE(plaintext.fd(), 0);
  constexpr char kPlaintext[] = "plaintext";
  ASSERT_EQ(sizeof(kPlaintext),
            ::send(plaintext.fd(), kPlaintext, sizeof(kPlaintext), MSG_NOSIGNAL));
  unsigned char reply[7];
  auto bytesRead = ::recv(plaintext.fd(), reply, sizeof(reply), MSG_WAITALL);
  if (bytesRead > 0) {
    EXPECT_EQ(SSL3_RT_ALERT, reply[0]);
    bytesRead = ::recv(plaintext.fd(), reply, sizeof(reply), 0);
  }
  EXPECT_TRUE(bytesRead == 0 || (bytesRead < 0 && errno == ECONNRESET));
}

}  // namespace nebula

int main(int argc, char** argv) {
  testing::InitGoogleTest(&argc, argv);
  folly::init(&argc, &argv, true);
  folly::ssl::init();
  return RUN_ALL_TESTS();
}
