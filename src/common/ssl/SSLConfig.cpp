/* Copyright (c) 2021 vesoft inc. All rights reserved.
 *
 * This source code is licensed under Apache 2.0 License.
 */

#include "common/ssl/SSLConfig.h"

#include <folly/io/async/PasswordInFile.h>
#include <thrift/lib/cpp2/server/ThriftServer.h>
#include <wangle/ssl/SSLCacheOptions.h>
#include <wangle/ssl/SSLContextManager.h>

DEFINE_string(cert_path, "", "Path to cert pem.");
DEFINE_string(key_path, "", "Path to cert key.");
DEFINE_string(password_path, "", "Path to password.");
DEFINE_string(ca_path, "", "Path to trusted CA file.");
DEFINE_string(ca_client_path, "", "Path to trusted client CA file for Meta RPCs.");
DEFINE_bool(enable_ssl, false, "Whether to enable ssl.");
DEFINE_bool(enable_graph_ssl, false, "Whether to enable ssl of graph server.");
DEFINE_bool(enable_meta_ssl, false, "Whether to enable ssl of meta server.");
DEFINE_bool(require_meta_mtls, false, "Require a trusted client certificate for Meta RPCs.");
DEFINE_string(ssl_server_SAN, "", "The subject alternative name of the peer server to verify.");

namespace nebula {

std::shared_ptr<wangle::SSLContextConfig> sslContextConfig() {
  auto sslCfg = std::make_shared<wangle::SSLContextConfig>();
  sslCfg->addCertificate(FLAGS_cert_path, FLAGS_key_path, FLAGS_password_path);
  sslCfg->clientVerification = folly::SSLContext::VerifyClientCertificate::DO_NOT_REQUEST;
  sslCfg->isDefault = true;
  return sslCfg;
}

Status configureMetaServerTLS(apache::thrift::ThriftServer& server) {
  try {
    const bool sslEnabled = FLAGS_enable_ssl || FLAGS_enable_meta_ssl;
    if (!FLAGS_require_meta_mtls) {
      if (sslEnabled) {
        server.setSSLConfig(sslContextConfig());
      }
      return Status::OK();
    }

    if (!sslEnabled) {
      return Status::Error("require_meta_mtls needs enable_meta_ssl or enable_ssl");
    }
    if (FLAGS_cert_path.empty() || FLAGS_key_path.empty() || FLAGS_ca_client_path.empty()) {
      return Status::Error("require_meta_mtls needs cert_path, key_path and ca_client_path");
    }

    auto config = sslContextConfig();
    config->clientCAFile = FLAGS_ca_client_path;
    config->clientVerification = folly::SSLContext::VerifyClientCertificate::ALWAYS;
    wangle::SSLContextManager validator("Meta RPC", true, nullptr);
    validator.addSSLContextConfig(*config, {}, nullptr, {}, nullptr);

    server.setSSLPolicy(apache::thrift::SSLPolicy::REQUIRED);
    server.setAllowPlaintextOnLoopback(false);
    server.setSSLConfig(std::move(config));
    return Status::OK();
  } catch (const std::exception& ex) {
    return Status::Error("Invalid Meta RPC TLS configuration: %s", ex.what());
  }
}

std::shared_ptr<folly::SSLContext> createSSLContext() {
  auto context = std::make_shared<folly::SSLContext>();
  if (!FLAGS_ca_path.empty()) {
    context->loadTrustedCertificates(FLAGS_ca_path.c_str());
    context->authenticate(true, !FLAGS_ssl_server_SAN.empty(), FLAGS_ssl_server_SAN);
    // verify the server cert
    context->setVerificationOption(folly::SSLContext::SSLVerifyPeerEnum::VERIFY);
  }
  if (!FLAGS_cert_path.empty() && !FLAGS_key_path.empty()) {
    if (!FLAGS_password_path.empty()) {
      context->passwordCollector(std::make_shared<folly::PasswordInFile>(FLAGS_password_path));
    }
    context->loadCertKeyPairFromFiles(FLAGS_cert_path.c_str(), FLAGS_key_path.c_str(), "PEM", "PEM");
  }
  folly::ssl::setSignatureAlgorithms<folly::ssl::SSLCommonOptions>(*context);
  return context;
}

}  // namespace nebula
