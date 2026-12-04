// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef CURLSSLOPT_SCHANNEL_AIA
#error This test requires the patched bundled curl
#endif

#define SET(opt, value) do { \
    if(curl_easy_setopt(curl, opt, value) != CURLE_OK) goto cleanup; \
} while(0)

int main(int argc, char **argv)
{
    if(argc != 3 || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 2;
    int result = 2;
    CURL *curl = curl_easy_init();
    struct curl_slist *headers = NULL;
    char *pem = NULL;
    const curl_version_info_data *version = curl_version_info(CURLVERSION_NOW);
    if(!curl || !version || !version->ssl_version ||
       !strstr(version->ssl_version, "Schannel"))
        goto cleanup;
    printf("TLS backend: %s (%s)\n", version->ssl_version, version->version);
    headers = curl_slist_append(NULL, "Authorization: Bearer FAKE_SCHANNEL_TEST_TOKEN");
    if(!headers) goto cleanup;
    SET(CURLOPT_HTTPHEADER, headers);
    SET(CURLOPT_URL, argv[1]);
    SET(CURLOPT_PROXY, "");
    SET(CURLOPT_CONNECT_ONLY, 2L);
    SET(CURLOPT_CONNECTTIMEOUT, 20L);
    SET(CURLOPT_TIMEOUT, 30L);
    SET(CURLOPT_SSL_VERIFYPEER, 1L);
    SET(CURLOPT_SSL_VERIFYHOST, 2L);
    SET(CURLOPT_CAINFO, NULL);
    SET(CURLOPT_FOLLOWLOCATION, 0L);
    if(strcmp(argv[2], "-") != 0) {
        FILE *file = fopen(argv[2], "rb");
        if(!file) goto cleanup;
        if(fseek(file, 0, SEEK_END) != 0) { fclose(file); goto cleanup; }
        long length = ftell(file);
        if(length <= 0 || length > 1024*1024 || fseek(file, 0, SEEK_SET) != 0) {
            fclose(file); goto cleanup;
        }
        pem = malloc((size_t)length);
        if(!pem || fread(pem, 1, (size_t)length, file) != (size_t)length) {
            fclose(file); goto cleanup;
        }
        fclose(file);
        struct curl_blob blob = {pem, (size_t)length, CURL_BLOB_COPY};
        SET(CURLOPT_SSL_OPTIONS, (long)(CURLSSLOPT_NO_PARTIALCHAIN | CURLSSLOPT_SCHANNEL_AIA));
        SET(CURLOPT_CAINFO_BLOB, &blob);
    }
    CURLcode code = curl_easy_perform(curl);
    printf("CURLcode=%d (%s)\n", (int)code, curl_easy_strerror(code));
    result = code == CURLE_OK ? 0 :
        (code == CURLE_PEER_FAILED_VERIFICATION || code == CURLE_SSL_CONNECT_ERROR ? 1 : 2);
cleanup:
    curl_easy_cleanup(curl);
    curl_slist_free_all(headers);
    free(pem);
    curl_global_cleanup();
    return result;
}
