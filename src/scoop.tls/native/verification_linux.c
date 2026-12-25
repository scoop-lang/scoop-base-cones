#include "verification_store.h"

ScoopTlsStep scoop_tls_verify_platform(ScoopTlsVerification *work) {
  return scoop_tls_verify_store(work);
}
