#pragma once
// The original Access key stays independent of the web-only credential.
struct WebIdentity {
    char user[33];
    uint8_t salt[16], verifier[32];
} identity{};
bool customWeb, cachedWeb;
uint8_t cacheSalt[32], cachedHeader[32];

bool russianWeb() {
    String cookies=";"+web.header("Cookie")+";";
    cookies.replace("; ",";");
    return cookies.indexOf(";cwc_lang=ru;")>=0;
}
bool validLogin(const String &name) {
    return name.length() && name.length()<=32 &&
        strspn(name.c_str(),"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._-")==name.length();
}
bool validPassword(const String &pass) {
    if (pass.length()<8 || pass.length()>64) return false;
    for (size_t i=0;i<pass.length();++i) if (pass[i]<32 || pass[i]>126) return false;
    return true;
}
void loadWebIdentity() {
    cachedWeb=false;
    esp_fill_random(cacheSalt,sizeof(cacheSalt));
    customWeb=storageReady && storage.isKey("webAuth");
    if (customWeb) {
        if (storage.getBytesLength("webAuth")!=sizeof(identity) ||
            storage.getBytes("webAuth",&identity,sizeof(identity))!=sizeof(identity) ||
            identity.user[32] || !validLogin(identity.user)) {
            identity={}; // Fail closed until reset over USB.
            Serial.println("Web credentials invalid. Send RESET WEB over USB.");
        }
    } else strlcpy(identity.user,"admin",sizeof(identity.user));
}
bool derivePassword(const String &pass,const uint8_t *salt,uint8_t *out) {
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    int rc=mbedtls_md_setup(&ctx,mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),1);
    if (!rc) rc=mbedtls_pkcs5_pbkdf2_hmac(&ctx,
        reinterpret_cast<const uint8_t*>(pass.c_str()),pass.length(),salt,16,12000,32,out);
    mbedtls_md_free(&ctx);
    return rc==0;
}
bool equalDigest(const uint8_t *a,const uint8_t *b) {
    volatile uint8_t diff=0;
    for (size_t i=0;i<32;++i) diff|=a[i]^b[i];
    return diff==0;
}
bool webLogin() {
    if (!customWeb) return web.authenticate("admin",accessKey);
    String header=web.header("Authorization");
    if (!identity.user[0] || !header.startsWith("Basic ") || header.length()>140) return false;
    uint8_t digest[32];
    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),cacheSalt,sizeof(cacheSalt),
            reinterpret_cast<const uint8_t*>(header.c_str()),header.length(),digest)) return false;
    // Polling and multipart OTA requests must not repeat PBKDF2 on every call.
    if (cachedWeb && equalDigest(digest,cachedHeader)) return true;
    uint8_t decoded[98]={};
    size_t n=0;
    if (mbedtls_base64_decode(decoded,sizeof(decoded)-1,&n,
        reinterpret_cast<const uint8_t*>(header.c_str()+6),header.length()-6)) return false;
    size_t u=strlen(identity.user);
    if (n<=u || decoded[u]!=':' || memcmp(decoded,identity.user,u) || memchr(decoded,0,n)) return false;
    String pass(reinterpret_cast<char*>(decoded+u+1));
    mbedtls_platform_zeroize(decoded,sizeof(decoded));
    uint8_t computed[32];
    if (!validPassword(pass) || !derivePassword(pass,identity.salt,computed) ||
        !equalDigest(computed,identity.verifier)) return false;
    memcpy(cachedHeader,digest,32);
    cachedWeb=true;
    return true;
}

void updateWebLogin() {
    if (!allowed()) return;
    String user=web.arg("user"), pass=web.arg("password"), current=web.arg("current");
    if (!validLogin(user) || !validPassword(pass) || !validPassword(current))
        return web.send(400,"text/plain","format");
    if (!web.authenticate(identity.user,current.c_str()))
        return web.send(403,"text/plain","current");
    WebIdentity next{};
    user.toCharArray(next.user,sizeof(next.user));
    esp_fill_random(next.salt,sizeof(next.salt));
    if (!storageReady || !derivePassword(pass,next.salt,next.verifier) ||
        storage.putBytes("webAuth",&next,sizeof(next))!=sizeof(next))
        return web.send(500,"text/plain","storage");
    identity=next;
    customWeb=true;
    cachedWeb=false;
    web.send(200,"text/plain","OK");
}

void serialWebRecovery() {
    static char line[16];
    static size_t pos;
    for (int i=0;i<32 && Serial.available();++i) {
        char c=Serial.read();
        if (c=='\r' || c=='\n') {
            if (pos==9 && !memcmp(line,"RESET WEB",9)) {
                if (storageReady && (!storage.isKey("webAuth") || storage.remove("webAuth"))) {
                    loadWebIdentity();
                    Serial.println("Web login restored: admin / original Access key");
                } else Serial.println("Web reset failed");
            }
            pos=0;
        } else if (pos<sizeof(line)) line[pos++]=c;
    }
}
