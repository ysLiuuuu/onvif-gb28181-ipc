/*
 * onvif_device_service.c —— ONVIF Device 和 Media 核心操作实现
 *
 * 实现:
 *   - __tds__GetDeviceInformation        —— 设备基本信息
 *   - __tds__GetCapabilities             —— 设备能力清单
 *   - __tds__GetSystemDateAndTime        —— 系统时间(UTC)
 *   - __trt__GetProfiles                 —— 媒体配置档
 *   - __trt__GetVideoSources             —— 视频源列表
 *   - __trt__GetVideoSourceConfigurations —— 视频源配置列表
 *   - __trt__GetVideoEncoderConfigurations—— 编码器配置列表
 *   - __trt__GetStreamUri               —— RTSP 流地址
 */
#include "soapH.h"
#include <stdio.h>
#include <string.h>
#include "CameraConfig.h"
#include <time.h> // GetSystemDateAndTime 读取系统时间用

// 从 main.c 导入的设备 HTTP 地址(需要从中提取 host:port,拼其他服务端点)
extern char* g_device_xaddrs;

/* 由统一 JSON 配置在 fork 前设置，ONVIF 子进程继承这些值。 */
static int g_media_width = CAM_WIDTH;
static int g_media_height = CAM_HEIGHT;
static int g_media_fps = CAM_FPS;
static int g_media_bitrate_kbps = CAM_BPS_TARGET / 1000;
static int g_media_gop = CAM_GOP;
static int g_rtsp_port = RTSP_PORT;
static char g_rtsp_app[64] = "live";
static char g_rtsp_stream[64] = "main";

void onvif_set_media_config(int width, int height, int fps, int bitrate_kbps, int gop,
                            int rtsp_port, const char* app, const char* stream) {
    g_media_width = width;
    g_media_height = height;
    g_media_fps = fps;
    g_media_bitrate_kbps = bitrate_kbps;
    g_media_gop = gop;
    g_rtsp_port = rtsp_port;
    snprintf(g_rtsp_app, sizeof(g_rtsp_app), "%s", app);
    snprintf(g_rtsp_stream, sizeof(g_rtsp_stream), "%s", stream);
}

// =========================================================================
// __tds__GetDeviceInformation —— 返回设备基本信息(厂商/型号/固件/序列号)
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __tds__GetDeviceInformation(
    struct soap* soap, struct _tds__GetDeviceInformation* tds__GetDeviceInformation,
    struct _tds__GetDeviceInformationResponse* tds__GetDeviceInformationResponse) {
    (void)soap;
    (void)tds__GetDeviceInformation;

    tds__GetDeviceInformationResponse->Manufacturer = "Orange Pi";
    tds__GetDeviceInformationResponse->Model = "5 Plus";
    tds__GetDeviceInformationResponse->FirmwareVersion = "1.0.0";
    tds__GetDeviceInformationResponse->SerialNumber = "464a4854-4656-4242-4530";
    tds__GetDeviceInformationResponse->HardwareId = "RK3588";
    return SOAP_OK;
}

// =========================================================================
// __tds__GetCapabilities —— 返回设备能力清单
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__tds__GetCapabilities(struct soap* soap, struct _tds__GetCapabilities* tds__GetCapabilities,
                       struct _tds__GetCapabilitiesResponse* tds__GetCapabilitiesResponse) {
    (void)tds__GetCapabilities; // 客户端可传 Category 过滤,这里返回全部能力忽略它

    // 1. 分配顶层 Capabilities 结构体
    struct tt__Capabilities* caps =
        (struct tt__Capabilities*)soap_malloc(soap, sizeof(struct tt__Capabilities));
    memset(caps, 0, sizeof(*caps));

    // ---- Device Capabilities ----
    struct tt__DeviceCapabilities* device =
        (struct tt__DeviceCapabilities*)soap_malloc(soap, sizeof(struct tt__DeviceCapabilities));
    memset(device, 0, sizeof(*device));
    // Device 服务的 XAddr 就是 g_device_xaddrs(已包含完整 URL)
    device->XAddr = g_device_xaddrs;
    caps->Device = device;

    // ---- Media Capabilities ----
    struct tt__MediaCapabilities* media =
        (struct tt__MediaCapabilities*)soap_malloc(soap, sizeof(struct tt__MediaCapabilities));
    memset(media, 0, sizeof(*media));

    // Media 服务的 XAddr:从 device_xaddrs 中提取 host:port,替换路径为 /onvif/media_service
    // 假设 g_device_xaddrs 格式为 "http://192.168.137.2:8080/onvif/device_service"
    // 提取前缀 "http://192.168.137.2:8080" + "/onvif/media_service"
    char media_xaddr[256];
    const char* last_slash = strrchr(g_device_xaddrs, '/');
    if (last_slash && last_slash > g_device_xaddrs + 7) { // 确保不是 http:// 里的斜杠
        size_t prefix_len = last_slash - g_device_xaddrs;
        snprintf(media_xaddr, sizeof(media_xaddr), "%.*s/onvif/media_service", (int)prefix_len,
                 g_device_xaddrs);
    } else {
        // fallback:直接拼接(不应该走到这)
        snprintf(media_xaddr, sizeof(media_xaddr), "%s/../media_service", g_device_xaddrs);
    }
    media->XAddr = soap_strdup(soap, media_xaddr);

    // StreamingCapabilities:指示支持哪些 RTP 传输方式(这里简单声明都支持)
    struct tt__RealTimeStreamingCapabilities* streaming =
        (struct tt__RealTimeStreamingCapabilities*)soap_malloc(
            soap, sizeof(struct tt__RealTimeStreamingCapabilities));
    memset(streaming, 0, sizeof(*streaming));

    // 分配 boolean 枚举指针并设为 true
    enum xsd__boolean* rtp_multicast =
        (enum xsd__boolean*)soap_malloc(soap, sizeof(enum xsd__boolean));
    *rtp_multicast = xsd__boolean__false_;
    streaming->RTPMulticast = rtp_multicast;

    enum xsd__boolean* rtp_tcp = (enum xsd__boolean*)soap_malloc(soap, sizeof(enum xsd__boolean));
    *rtp_tcp = xsd__boolean__true_;
    streaming->RTP_USCORETCP = rtp_tcp;

    enum xsd__boolean* rtp_rtsp_tcp =
        (enum xsd__boolean*)soap_malloc(soap, sizeof(enum xsd__boolean));
    *rtp_rtsp_tcp = xsd__boolean__true_;
    streaming->RTP_USCORERTSP_USCORETCP = rtp_rtsp_tcp;

    media->StreamingCapabilities = streaming;
    media->__size = 0; // __any 数组为空
    caps->Media = media;

    // 其他能力(Analytics/Events/PTZ/Imaging)暂不实现,留 NULL
    caps->Analytics = NULL;
    caps->Events = NULL;
    caps->PTZ = NULL;
    caps->Imaging = NULL;
    caps->Extension = NULL;

    tds__GetCapabilitiesResponse->Capabilities = caps;
    return SOAP_OK;
}

// =========================================================================
// __trt__GetProfiles —— 返回媒体配置档(Profile)
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__trt__GetProfiles(struct soap* soap, struct _trt__GetProfiles* trt__GetProfiles,
                   struct _trt__GetProfilesResponse* trt__GetProfilesResponse) {
    (void)trt__GetProfiles; // 无请求参数

    // 创建一个 Profile 数组(这里只返回 1 个 Profile)
    trt__GetProfilesResponse->__sizeProfiles = 1;
    trt__GetProfilesResponse->Profiles =
        (struct tt__Profile*)soap_malloc(soap, sizeof(struct tt__Profile));

    struct tt__Profile* profile = &trt__GetProfilesResponse->Profiles[0];
    memset(profile, 0, sizeof(*profile));

    profile->Name = "MainProfile";
    profile->token = "profile_1";

    // ---- VideoSourceConfiguration ----
    struct tt__VideoSourceConfiguration* vsc = (struct tt__VideoSourceConfiguration*)soap_malloc(
        soap, sizeof(struct tt__VideoSourceConfiguration));
    memset(vsc, 0, sizeof(*vsc));

    vsc->Name = "VideoSourceConfig1";
    vsc->token = "vsc_token_1";
    vsc->UseCount = 1;
    vsc->SourceToken = "video_source_0"; // 指向实际的视频源硬件

    // Bounds 与板端当前采集配置保持一致（CAM_WIDTHxCAM_HEIGHT）。
    struct tt__IntRectangle* bounds =
        (struct tt__IntRectangle*)soap_malloc(soap, sizeof(struct tt__IntRectangle));
    bounds->x = 0;
    bounds->y = 0;
    bounds->width = g_media_width;
    bounds->height = g_media_height;
    vsc->Bounds = bounds;
    vsc->__size = 0;
    vsc->Extension = NULL;

    profile->VideoSourceConfiguration = vsc;

    // ---- VideoEncoderConfiguration ----
    struct tt__VideoEncoderConfiguration* vec = (struct tt__VideoEncoderConfiguration*)soap_malloc(
        soap, sizeof(struct tt__VideoEncoderConfiguration));
    memset(vec, 0, sizeof(*vec));

    vec->Name = "VideoEncoderConfig1";
    vec->token = "vec_token_1";
    vec->UseCount = 1;
    vec->Encoding = tt__VideoEncoding__H264;

    // Resolution: CAM_WIDTHxCAM_HEIGHT
    struct tt__VideoResolution* resolution =
        (struct tt__VideoResolution*)soap_malloc(soap, sizeof(struct tt__VideoResolution));
    resolution->Width = g_media_width;
    resolution->Height = g_media_height;
    vec->Resolution = resolution;

    vec->Quality = 4.0f; // 质量(1-5,典型值 4)

    // RateControl:帧率 25fps,码率 4096 kbps
    struct tt__VideoRateControl* rate =
        (struct tt__VideoRateControl*)soap_malloc(soap, sizeof(struct tt__VideoRateControl));
    rate->FrameRateLimit = g_media_fps;
    rate->EncodingInterval = 1;
    rate->BitrateLimit = g_media_bitrate_kbps;
    vec->RateControl = rate;

    // H.264 配置:GOP 长度 50,Main Profile
    struct tt__H264Configuration* h264 =
        (struct tt__H264Configuration*)soap_malloc(soap, sizeof(struct tt__H264Configuration));
    h264->GovLength = g_media_gop;
    h264->H264Profile = tt__H264Profile__Main;
    vec->H264 = h264;
    vec->MPEG4 = NULL;

    // Multicast:默认禁用(AutoStart = false)
    struct tt__MulticastConfiguration* multicast = (struct tt__MulticastConfiguration*)soap_malloc(
        soap, sizeof(struct tt__MulticastConfiguration));
    memset(multicast, 0, sizeof(*multicast));

    struct tt__IPAddress* mcast_addr =
        (struct tt__IPAddress*)soap_malloc(soap, sizeof(struct tt__IPAddress));
    mcast_addr->Type = tt__IPType__IPv4;
    mcast_addr->IPv4Address = "0.0.0.0"; // 未启用时填 0.0.0.0
    mcast_addr->IPv6Address = NULL;
    multicast->Address = mcast_addr;
    multicast->Port = 0;
    multicast->TTL = 1;
    multicast->AutoStart = xsd__boolean__false_;
    multicast->__size = 0;

    vec->Multicast = multicast;
    vec->SessionTimeout = "PT60S"; // RTSP 会话超时 60 秒(ISO 8601 duration)
    vec->__size = 0;
    vec->GuaranteedFrameRate = NULL;

    profile->VideoEncoderConfiguration = vec;

    // 其他配置(Audio/PTZ/Analytics/Metadata)暂不填
    profile->AudioSourceConfiguration = NULL;
    profile->AudioEncoderConfiguration = NULL;
    profile->VideoAnalyticsConfiguration = NULL;
    profile->PTZConfiguration = NULL;
    profile->MetadataConfiguration = NULL;
    profile->Extension = NULL;
    profile->fixed = NULL;

    return SOAP_OK;
}

// =========================================================================
// 内部辅助:构建一个完整的 VideoEncoderConfiguration(GetProfiles/GetVEC 共用)
// =========================================================================
static void fill_video_encoder_config(struct soap* soap,
                                      struct tt__VideoEncoderConfiguration* vec) {
    vec->Name = "VideoEncoderConfig1";
    vec->token = "vec_token_1";
    vec->UseCount = 1;
    vec->Encoding = tt__VideoEncoding__H264;

    struct tt__VideoResolution* res =
        (struct tt__VideoResolution*)soap_malloc(soap, sizeof(struct tt__VideoResolution));
    res->Width = g_media_width;
    res->Height = g_media_height;
    vec->Resolution = res;

    vec->Quality = 4.0f;

    struct tt__VideoRateControl* rate =
        (struct tt__VideoRateControl*)soap_malloc(soap, sizeof(struct tt__VideoRateControl));
    rate->FrameRateLimit = g_media_fps;
    rate->EncodingInterval = 1;
    rate->BitrateLimit = g_media_bitrate_kbps;
    vec->RateControl = rate;

    struct tt__H264Configuration* h264 =
        (struct tt__H264Configuration*)soap_malloc(soap, sizeof(struct tt__H264Configuration));
    h264->GovLength = g_media_gop;
    h264->H264Profile = tt__H264Profile__Main;
    vec->H264 = h264;
    vec->MPEG4 = NULL;

    struct tt__MulticastConfiguration* mc = (struct tt__MulticastConfiguration*)soap_malloc(
        soap, sizeof(struct tt__MulticastConfiguration));
    memset(mc, 0, sizeof(*mc));
    struct tt__IPAddress* mc_addr =
        (struct tt__IPAddress*)soap_malloc(soap, sizeof(struct tt__IPAddress));
    mc_addr->Type = tt__IPType__IPv4;
    mc_addr->IPv4Address = "0.0.0.0";
    mc->Address = mc_addr;
    mc->Port = 0;
    mc->TTL = 1;
    mc->AutoStart = xsd__boolean__false_;
    vec->Multicast = mc;

    vec->SessionTimeout = "PT60S";
    vec->__size = 0;
    vec->GuaranteedFrameRate = NULL;
}

// 内部辅助:构建一个完整的 VideoSourceConfiguration(GetProfiles/GetVSC 共用)
static void fill_video_source_config(struct soap* soap, struct tt__VideoSourceConfiguration* vsc) {
    vsc->Name = "VideoSourceConfig1";
    vsc->token = "vsc_token_1";
    vsc->UseCount = 1;
    vsc->SourceToken = "video_source_0";

    struct tt__IntRectangle* bounds =
        (struct tt__IntRectangle*)soap_malloc(soap, sizeof(struct tt__IntRectangle));
    bounds->x = 0;
    bounds->y = 0;
    bounds->width = g_media_width;
    bounds->height = g_media_height;
    vsc->Bounds = bounds;
    vsc->__size = 0;
    vsc->Extension = NULL;
    vsc->ViewMode = NULL;
    vsc->__anyAttribute = NULL;
}

// =========================================================================
// __tds__GetSystemDateAndTime —— 返回设备当前 UTC 时间
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __tds__GetSystemDateAndTime(
    struct soap* soap, struct _tds__GetSystemDateAndTime* tds__GetSystemDateAndTime,
    struct _tds__GetSystemDateAndTimeResponse* tds__GetSystemDateAndTimeResponse) {
    (void)tds__GetSystemDateAndTime;

    // 读取系统 UTC 时间
    time_t now = time(NULL);
    struct tm utc;
    gmtime_r(&now, &utc);

    struct tt__SystemDateTime* sdt =
        (struct tt__SystemDateTime*)soap_malloc(soap, sizeof(struct tt__SystemDateTime));
    memset(sdt, 0, sizeof(*sdt));
    sdt->DateTimeType = tt__SetDateTimeType__NTP;
    sdt->DaylightSavings = xsd__boolean__false_;
    sdt->TimeZone = NULL;
    sdt->LocalDateTime = NULL;

    // 填 UTCDateTime
    struct tt__DateTime* dt = (struct tt__DateTime*)soap_malloc(soap, sizeof(struct tt__DateTime));

    struct tt__Time* t = (struct tt__Time*)soap_malloc(soap, sizeof(struct tt__Time));
    t->Hour = utc.tm_hour;
    t->Minute = utc.tm_min;
    t->Second = utc.tm_sec;

    struct tt__Date* d = (struct tt__Date*)soap_malloc(soap, sizeof(struct tt__Date));
    d->Year = utc.tm_year + 1900;
    d->Month = utc.tm_mon + 1;
    d->Day = utc.tm_mday;

    dt->Time = t;
    dt->Date = d;
    sdt->UTCDateTime = dt;

    tds__GetSystemDateAndTimeResponse->SystemDateAndTime = sdt;
    return SOAP_OK;
}

// =========================================================================
// __trt__GetVideoSources —— 返回物理视频输入源列表
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__trt__GetVideoSources(struct soap* soap, struct _trt__GetVideoSources* trt__GetVideoSources,
                       struct _trt__GetVideoSourcesResponse* trt__GetVideoSourcesResponse) {
    (void)trt__GetVideoSources;

    trt__GetVideoSourcesResponse->__sizeVideoSources = 1;
    trt__GetVideoSourcesResponse->VideoSources =
        (struct tt__VideoSource*)soap_malloc(soap, sizeof(struct tt__VideoSource));

    struct tt__VideoSource* vs = &trt__GetVideoSourcesResponse->VideoSources[0];
    memset(vs, 0, sizeof(*vs));
    vs->token = "video_source_0";
    vs->Framerate = (float)g_media_fps;

    struct tt__VideoResolution* res =
        (struct tt__VideoResolution*)soap_malloc(soap, sizeof(struct tt__VideoResolution));
    res->Width = g_media_width;
    res->Height = g_media_height;
    vs->Resolution = res;
    vs->Imaging = NULL;
    vs->Extension = NULL;

    return SOAP_OK;
}

// =========================================================================
// __trt__GetVideoSourceConfigurations —— 返回视频源配置列表
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __trt__GetVideoSourceConfigurations(
    struct soap* soap, struct _trt__GetVideoSourceConfigurations* trt__GetVideoSourceConfigurations,
    struct _trt__GetVideoSourceConfigurationsResponse* trt__GetVideoSourceConfigurationsResponse) {
    (void)trt__GetVideoSourceConfigurations;

    trt__GetVideoSourceConfigurationsResponse->__sizeConfigurations = 1;
    trt__GetVideoSourceConfigurationsResponse->Configurations =
        (struct tt__VideoSourceConfiguration*)soap_malloc(
            soap, sizeof(struct tt__VideoSourceConfiguration));

    memset(&trt__GetVideoSourceConfigurationsResponse->Configurations[0], 0,
           sizeof(struct tt__VideoSourceConfiguration));
    fill_video_source_config(soap, &trt__GetVideoSourceConfigurationsResponse->Configurations[0]);
    return SOAP_OK;
}

// =========================================================================
// __trt__GetVideoEncoderConfigurations —— 返回视频编码器配置列表
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __trt__GetVideoEncoderConfigurations(
    struct soap* soap,
    struct _trt__GetVideoEncoderConfigurations* trt__GetVideoEncoderConfigurations,
    struct _trt__GetVideoEncoderConfigurationsResponse*
        trt__GetVideoEncoderConfigurationsResponse) {
    (void)trt__GetVideoEncoderConfigurations;

    trt__GetVideoEncoderConfigurationsResponse->__sizeConfigurations = 1;
    trt__GetVideoEncoderConfigurationsResponse->Configurations =
        (struct tt__VideoEncoderConfiguration*)soap_malloc(
            soap, sizeof(struct tt__VideoEncoderConfiguration));

    memset(&trt__GetVideoEncoderConfigurationsResponse->Configurations[0], 0,
           sizeof(struct tt__VideoEncoderConfiguration));
    fill_video_encoder_config(soap, &trt__GetVideoEncoderConfigurationsResponse->Configurations[0]);
    return SOAP_OK;
}

// =========================================================================
// __trt__GetStreamUri —— 返回指定 Profile 的 RTSP 流地址
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__trt__GetStreamUri(struct soap* soap, struct _trt__GetStreamUri* trt__GetStreamUri,
                    struct _trt__GetStreamUriResponse* trt__GetStreamUriResponse) {
    (void)trt__GetStreamUri; // 可按 ProfileToken 返回不同流,此处只有一个 profile

    // 从 g_device_xaddrs 提取 host:port 用于构造 RTSP URI
    // g_device_xaddrs 格式:"http://192.168.137.2:8080/onvif/device_service"
    // 目标格式:         "rtsp://192.168.137.2:554/stream/main"
    char rtsp_uri[256];
    const char* http_prefix = "http://";
    const char* p = g_device_xaddrs;
    if (strncmp(p, http_prefix, strlen(http_prefix)) == 0)
        p += strlen(http_prefix); // p 指向 "192.168.137.2:8080/..."

    // 截取到第一个 '/' 即为 host:port 部分
    const char* slash = strchr(p, '/');
    int host_port_len = slash ? (int)(slash - p) : (int)strlen(p);

    // 去掉 HTTP 端口,只保留 host
    char host[64] = {0};
    const char* colon = memchr(p, ':', host_port_len);
    if (colon)
        snprintf(host, sizeof(host), "%.*s", (int)(colon - p), p);
    else
        snprintf(host, sizeof(host), "%.*s", host_port_len, p);

    // ZLMediaKit 媒体源使用 app=live、stream=main。
    snprintf(rtsp_uri, sizeof(rtsp_uri), "rtsp://%s:%d/%s/%s", host, g_rtsp_port, g_rtsp_app,
             g_rtsp_stream);

    struct tt__MediaUri* media_uri =
        (struct tt__MediaUri*)soap_malloc(soap, sizeof(struct tt__MediaUri));
    memset(media_uri, 0, sizeof(*media_uri));
    media_uri->Uri = soap_strdup(soap, rtsp_uri);
    media_uri->InvalidAfterConnect = xsd__boolean__false_;
    media_uri->InvalidAfterReboot = xsd__boolean__true_;
    media_uri->Timeout = "PT60S"; // URI 有效期 60 秒

    trt__GetStreamUriResponse->MediaUri = media_uri;
    return SOAP_OK;
}

// =========================================================================
// __tds__GetServiceCapabilities —— 返回 Device 服务自身的能力集
// ODM 在 GetServices 之后立即调用此接口;返回全零(全部能力均可选)即可
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __tds__GetServiceCapabilities(
    struct soap* soap, struct _tds__GetServiceCapabilities* tds__GetServiceCapabilities,
    struct _tds__GetServiceCapabilitiesResponse* tds__GetServiceCapabilitiesResponse) {
    (void)tds__GetServiceCapabilities;

    struct tds__DeviceServiceCapabilities* caps =
        (struct tds__DeviceServiceCapabilities*)soap_malloc(
            soap, sizeof(struct tds__DeviceServiceCapabilities));
    memset(caps, 0, sizeof(*caps));

    // Network / Security / System 为 required,必须分配;字段全为可选指针,置零即可
    caps->Network = (struct tds__NetworkCapabilities*)soap_malloc(
        soap, sizeof(struct tds__NetworkCapabilities));
    memset(caps->Network, 0, sizeof(*caps->Network));

    caps->Security = (struct tds__SecurityCapabilities*)soap_malloc(
        soap, sizeof(struct tds__SecurityCapabilities));
    memset(caps->Security, 0, sizeof(*caps->Security));

    caps->System =
        (struct tds__SystemCapabilities*)soap_malloc(soap, sizeof(struct tds__SystemCapabilities));
    memset(caps->System, 0, sizeof(*caps->System));

    caps->Misc = NULL; // 可选,不填

    tds__GetServiceCapabilitiesResponse->Capabilities = caps;
    return SOAP_OK;
}

// =========================================================================
// __tds__GetServices —— 返回设备支持的 ONVIF 服务列表(ODM init 关键步骤)
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__tds__GetServices(struct soap* soap, struct _tds__GetServices* tds__GetServices,
                   struct _tds__GetServicesResponse* tds__GetServicesResponse) {
    (void)tds__GetServices; // IncludeCapability 标志,Capabilities 暂留 NULL

    // 构建 Media 服务 XAddr:替换 device_service 为 media_service
    char media_xaddr[256];
    const char* last_slash = strrchr(g_device_xaddrs, '/');
    if (last_slash && last_slash > g_device_xaddrs + 7)
        snprintf(media_xaddr, sizeof(media_xaddr), "%.*s/onvif/media_service",
                 (int)(last_slash - g_device_xaddrs), g_device_xaddrs);
    else
        snprintf(media_xaddr, sizeof(media_xaddr), "%s/media_service", g_device_xaddrs);

    const int N = 2;
    tds__GetServicesResponse->__sizeService = N;
    tds__GetServicesResponse->Service =
        (struct tds__Service*)soap_malloc(soap, N * sizeof(struct tds__Service));
    memset(tds__GetServicesResponse->Service, 0, N * sizeof(struct tds__Service));

    // Service[0]: Device Management
    struct tt__OnvifVersion* ver0 =
        (struct tt__OnvifVersion*)soap_malloc(soap, sizeof(struct tt__OnvifVersion));
    ver0->Major = 2;
    ver0->Minor = 0;
    tds__GetServicesResponse->Service[0].Namespace = "http://www.onvif.org/ver10/device/wsdl";
    tds__GetServicesResponse->Service[0].XAddr = g_device_xaddrs;
    tds__GetServicesResponse->Service[0].Capabilities = NULL;
    tds__GetServicesResponse->Service[0].Version = ver0;

    // Service[1]: Media
    struct tt__OnvifVersion* ver1 =
        (struct tt__OnvifVersion*)soap_malloc(soap, sizeof(struct tt__OnvifVersion));
    ver1->Major = 2;
    ver1->Minor = 0;
    tds__GetServicesResponse->Service[1].Namespace = "http://www.onvif.org/ver10/media/wsdl";
    tds__GetServicesResponse->Service[1].XAddr = soap_strdup(soap, media_xaddr);
    tds__GetServicesResponse->Service[1].Capabilities = NULL;
    tds__GetServicesResponse->Service[1].Version = ver1;

    return SOAP_OK;
}

// =========================================================================
// __tds__GetScopes —— 返回 WS-Discovery 范围列表(ODM 用于设备分类)
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __tds__GetScopes(struct soap* soap,
                                           struct _tds__GetScopes* tds__GetScopes,
                                           struct _tds__GetScopesResponse* tds__GetScopesResponse) {
    (void)tds__GetScopes;

    static const char* scope_items[] = {
        "onvif://www.onvif.org/type/video_encoder",
        "onvif://www.onvif.org/type/video_source",
        "onvif://www.onvif.org/hardware/OrangePi5Plus",
        "onvif://www.onvif.org/name/OrangePiCamera",
        "onvif://www.onvif.org/location/",
    };
    const int N = (int)(sizeof(scope_items) / sizeof(scope_items[0]));

    tds__GetScopesResponse->__sizeScopes = N;
    tds__GetScopesResponse->Scopes =
        (struct tt__Scope*)soap_malloc(soap, N * sizeof(struct tt__Scope));

    for (int i = 0; i < N; i++) {
        tds__GetScopesResponse->Scopes[i].ScopeDef = tt__ScopeDefinition__Fixed;
        tds__GetScopesResponse->Scopes[i].ScopeItem = (char*)scope_items[i];
    }

    return SOAP_OK;
}

// =========================================================================
// __tds__GetNetworkInterfaces —— 返回网络接口配置(ODM 需要此信息)
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __tds__GetNetworkInterfaces(
    struct soap* soap, struct _tds__GetNetworkInterfaces* tds__GetNetworkInterfaces,
    struct _tds__GetNetworkInterfacesResponse* tds__GetNetworkInterfacesResponse) {
    (void)tds__GetNetworkInterfaces;

    // 从 g_device_xaddrs 提取 IP("http://192.168.137.2:8080/..." → "192.168.137.2")
    char host[64] = "192.168.137.2"; // fallback
    const char* p = g_device_xaddrs;
    if (strncmp(p, "http://", 7) == 0)
        p += 7;
    const char* slash = strchr(p, '/');
    size_t hp_len = slash ? (size_t)(slash - p) : strlen(p);
    const char* colon = (const char*)memchr(p, ':', hp_len);
    if (colon)
        snprintf(host, sizeof(host), "%.*s", (int)(colon - p), p);
    else
        snprintf(host, sizeof(host), "%.*s", (int)hp_len, p);

    // 读取 eth0 MAC 地址
    char mac[18] = "00:00:00:00:00:00";
    FILE* mac_f = fopen("/sys/class/net/eth0/address", "r");
    if (mac_f) {
        if (fgets(mac, sizeof(mac), mac_f))
            mac[strcspn(mac, "\n")] = '\0';
        fclose(mac_f);
    }

    tds__GetNetworkInterfacesResponse->__sizeNetworkInterfaces = 1;
    tds__GetNetworkInterfacesResponse->NetworkInterfaces =
        (struct tt__NetworkInterface*)soap_malloc(soap, sizeof(struct tt__NetworkInterface));

    struct tt__NetworkInterface* iface = &tds__GetNetworkInterfacesResponse->NetworkInterfaces[0];
    memset(iface, 0, sizeof(*iface));

    iface->token = "eth0";
    iface->Enabled = xsd__boolean__true_;

    // Info:接口名 + MAC
    struct tt__NetworkInterfaceInfo* info = (struct tt__NetworkInterfaceInfo*)soap_malloc(
        soap, sizeof(struct tt__NetworkInterfaceInfo));
    memset(info, 0, sizeof(*info));
    info->Name = "eth0";
    info->HwAddress = soap_strdup(soap, mac);
    info->MTU = NULL;
    iface->Info = info;

    // IPv4:静态地址,前缀长度 /24
    struct tt__IPv4NetworkInterface* ipv4 = (struct tt__IPv4NetworkInterface*)soap_malloc(
        soap, sizeof(struct tt__IPv4NetworkInterface));
    memset(ipv4, 0, sizeof(*ipv4));
    ipv4->Enabled = xsd__boolean__true_;

    struct tt__IPv4Configuration* cfg =
        (struct tt__IPv4Configuration*)soap_malloc(soap, sizeof(struct tt__IPv4Configuration));
    memset(cfg, 0, sizeof(*cfg));
    cfg->DHCP = xsd__boolean__false_;

    struct tt__PrefixedIPv4Address* manual =
        (struct tt__PrefixedIPv4Address*)soap_malloc(soap, sizeof(struct tt__PrefixedIPv4Address));
    manual->Address = soap_strdup(soap, host);
    manual->PrefixLength = 24;
    cfg->__sizeManual = 1;
    cfg->Manual = manual;
    cfg->LinkLocal = NULL;
    cfg->FromDHCP = NULL;

    ipv4->Config = cfg;
    iface->IPv4 = ipv4;
    iface->IPv6 = NULL;
    iface->Link = NULL;
    iface->Extension = NULL;

    return SOAP_OK;
}

// =========================================================================
// __trt__GetProfile —— 按 ProfileToken 返回单个 Profile
// ONVIF 客户端在需要刷新单个 Profile 信息时调用此接口
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__trt__GetProfile(struct soap* soap, struct _trt__GetProfile* trt__GetProfile,
                  struct _trt__GetProfileResponse* trt__GetProfileResponse) {
    // 本设备只有一个 profile（token = "profile_1"），不认识的 token 返回错误
    if (!trt__GetProfile->ProfileToken || strcmp(trt__GetProfile->ProfileToken, "profile_1") != 0) {
        return soap_receiver_fault(soap, "No such profile", NULL);
    }

    struct tt__Profile* profile =
        (struct tt__Profile*)soap_malloc(soap, sizeof(struct tt__Profile));
    memset(profile, 0, sizeof(*profile));

    profile->Name = "MainProfile";
    profile->token = "profile_1";
    profile->fixed = NULL;

    // VideoSourceConfiguration（复用公共 helper）
    struct tt__VideoSourceConfiguration* vsc = (struct tt__VideoSourceConfiguration*)soap_malloc(
        soap, sizeof(struct tt__VideoSourceConfiguration));
    memset(vsc, 0, sizeof(*vsc));
    fill_video_source_config(soap, vsc);
    profile->VideoSourceConfiguration = vsc;

    // VideoEncoderConfiguration（复用公共 helper）
    struct tt__VideoEncoderConfiguration* vec = (struct tt__VideoEncoderConfiguration*)soap_malloc(
        soap, sizeof(struct tt__VideoEncoderConfiguration));
    memset(vec, 0, sizeof(*vec));
    fill_video_encoder_config(soap, vec);
    profile->VideoEncoderConfiguration = vec;

    // 其他配置（Audio/PTZ/Analytics）本设备不支持
    profile->AudioSourceConfiguration = NULL;
    profile->AudioEncoderConfiguration = NULL;
    profile->VideoAnalyticsConfiguration = NULL;
    profile->PTZConfiguration = NULL;
    profile->MetadataConfiguration = NULL;
    profile->Extension = NULL;

    trt__GetProfileResponse->Profile = profile;
    return SOAP_OK;
}

// =========================================================================
// __trt__GetSnapshotUri —— 返回指定 Profile 的 JPEG 快照地址
// ODM/VMS 等工具会调用此接口获取静态预览图
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__trt__GetSnapshotUri(struct soap* soap, struct _trt__GetSnapshotUri* trt__GetSnapshotUri,
                      struct _trt__GetSnapshotUriResponse* trt__GetSnapshotUriResponse) {
    (void)trt__GetSnapshotUri;
    (void)trt__GetSnapshotUriResponse;
    return soap_receiver_fault(soap, "Snapshot is not supported", NULL);
}

// =========================================================================
// __trt__GetAudioSources —— 返回设备的音频输入源列表
// 本设备有一路模拟麦克风（单声道），token = "audio_source_0"
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6
__trt__GetAudioSources(struct soap* soap, struct _trt__GetAudioSources* trt__GetAudioSources,
                       struct _trt__GetAudioSourcesResponse* trt__GetAudioSourcesResponse) {
    (void)trt__GetAudioSources;

    (void)soap;
    trt__GetAudioSourcesResponse->__sizeAudioSources = 0;
    trt__GetAudioSourcesResponse->AudioSources = NULL;
    return SOAP_OK;
}

// =========================================================================
// __trt__GetVideoSourceConfiguration —— 按 token 返回单个视频源配置
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __trt__GetVideoSourceConfiguration(
    struct soap* soap, struct _trt__GetVideoSourceConfiguration* trt__GetVideoSourceConfiguration,
    struct _trt__GetVideoSourceConfigurationResponse* trt__GetVideoSourceConfigurationResponse) {
    if (!trt__GetVideoSourceConfiguration->ConfigurationToken ||
        strcmp(trt__GetVideoSourceConfiguration->ConfigurationToken, "vsc_token_1") != 0) {
        return soap_receiver_fault(soap, "No such VideoSourceConfiguration", NULL);
    }

    struct tt__VideoSourceConfiguration* vsc = (struct tt__VideoSourceConfiguration*)soap_malloc(
        soap, sizeof(struct tt__VideoSourceConfiguration));
    memset(vsc, 0, sizeof(*vsc));
    fill_video_source_config(soap, vsc);

    trt__GetVideoSourceConfigurationResponse->Configuration = vsc;
    return SOAP_OK;
}

// =========================================================================
// __trt__GetVideoEncoderConfigurationOptions —— 返回编码器支持的能力范围
// ONVIF 客户端用此接口决定可设置哪些分辨率/帧率/码率
// =========================================================================
SOAP_FMAC5 int SOAP_FMAC6 __trt__GetVideoEncoderConfigurationOptions(
    struct soap* soap,
    struct _trt__GetVideoEncoderConfigurationOptions* trt__GetVideoEncoderConfigurationOptions,
    struct _trt__GetVideoEncoderConfigurationOptionsResponse*
        trt__GetVideoEncoderConfigurationOptionsResponse) {
    (void)trt__GetVideoEncoderConfigurationOptions; // token/profile 均可选，本设备只有一套

    // 当前编码链路为固定配置，不对外虚报可调能力。
    const int NUM_RES = 1;
    struct tt__VideoResolution* resolutions = (struct tt__VideoResolution*)soap_malloc(
        soap, sizeof(struct tt__VideoResolution) * NUM_RES);
    resolutions[0].Width = g_media_width;
    resolutions[0].Height = g_media_height;

    // H264 profiles 列表：Baseline / Main / High
    const int NUM_PROF = 1;
    enum tt__H264Profile* h264_profiles =
        (enum tt__H264Profile*)soap_malloc(soap, sizeof(enum tt__H264Profile) * NUM_PROF);
    h264_profiles[0] = tt__H264Profile__Main;

#define MAKE_RANGE(lo, hi)                                                                         \
    ({                                                                                             \
        struct tt__IntRange* _r =                                                                  \
            (struct tt__IntRange*)soap_malloc(soap, sizeof(struct tt__IntRange));                  \
        _r->Min = (lo);                                                                            \
        _r->Max = (hi);                                                                            \
        _r;                                                                                        \
    })

    struct tt__H264Options* h264_opts =
        (struct tt__H264Options*)soap_malloc(soap, sizeof(struct tt__H264Options));
    memset(h264_opts, 0, sizeof(*h264_opts));
    h264_opts->__sizeResolutionsAvailable = NUM_RES;
    h264_opts->ResolutionsAvailable = resolutions;
    h264_opts->GovLengthRange = MAKE_RANGE(g_media_gop, g_media_gop);
    h264_opts->FrameRateRange = MAKE_RANGE(g_media_fps, g_media_fps);
    h264_opts->EncodingIntervalRange = MAKE_RANGE(1, 1); // 固定 1
    h264_opts->__sizeH264ProfilesSupported = NUM_PROF;
    h264_opts->H264ProfilesSupported = h264_profiles;

    struct tt__VideoEncoderConfigurationOptions* opts =
        (struct tt__VideoEncoderConfigurationOptions*)soap_malloc(
            soap, sizeof(struct tt__VideoEncoderConfigurationOptions));
    memset(opts, 0, sizeof(*opts));
    opts->QualityRange = MAKE_RANGE(4, 4);
    opts->H264 = h264_opts;
    opts->JPEG = NULL;
    opts->MPEG4 = NULL;
    opts->Extension = NULL;
    opts->GuaranteedFrameRateSupported = NULL;

#undef MAKE_RANGE

    trt__GetVideoEncoderConfigurationOptionsResponse->Options = opts;
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __trt__GetVideoEncoderConfiguration(
    struct soap* soap, struct _trt__GetVideoEncoderConfiguration* req,
    struct _trt__GetVideoEncoderConfigurationResponse* resp) {
    if (!req->ConfigurationToken || strcmp(req->ConfigurationToken, "vec_token_1"))
        return soap_receiver_fault(soap, "No such VideoEncoderConfiguration", NULL);
    resp->Configuration = soap_malloc(soap, sizeof(*resp->Configuration));
    memset(resp->Configuration, 0, sizeof(*resp->Configuration));
    fill_video_encoder_config(soap, resp->Configuration);
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __trt__GetCompatibleVideoEncoderConfigurations(
    struct soap* soap, struct _trt__GetCompatibleVideoEncoderConfigurations* req,
    struct _trt__GetCompatibleVideoEncoderConfigurationsResponse* resp) {
    if (!req->ProfileToken || strcmp(req->ProfileToken, "profile_1"))
        return soap_receiver_fault(soap, "No such profile", NULL);
    resp->__sizeConfigurations = 1;
    resp->Configurations = soap_malloc(soap, sizeof(*resp->Configurations));
    memset(resp->Configurations, 0, sizeof(*resp->Configurations));
    fill_video_encoder_config(soap, resp->Configurations);
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __trt__GetCompatibleVideoSourceConfigurations(
    struct soap* soap, struct _trt__GetCompatibleVideoSourceConfigurations* req,
    struct _trt__GetCompatibleVideoSourceConfigurationsResponse* resp) {
    if (!req->ProfileToken || strcmp(req->ProfileToken, "profile_1"))
        return soap_receiver_fault(soap, "No such profile", NULL);
    resp->__sizeConfigurations = 1;
    resp->Configurations = soap_malloc(soap, sizeof(*resp->Configurations));
    memset(resp->Configurations, 0, sizeof(*resp->Configurations));
    fill_video_source_config(soap, resp->Configurations);
    return SOAP_OK;
}

static struct tt__IntRange* fixed_range(struct soap* soap, int value) {
    struct tt__IntRange* r = soap_malloc(soap, sizeof(*r));
    r->Min = value;
    r->Max = value;
    return r;
}

SOAP_FMAC5 int SOAP_FMAC6 __trt__GetVideoSourceConfigurationOptions(
    struct soap* soap, struct _trt__GetVideoSourceConfigurationOptions* req,
    struct _trt__GetVideoSourceConfigurationOptionsResponse* resp) {
    if (req->ConfigurationToken && strcmp(req->ConfigurationToken, "vsc_token_1"))
        return soap_receiver_fault(soap, "No such VideoSourceConfiguration", NULL);
    if (req->ProfileToken && strcmp(req->ProfileToken, "profile_1"))
        return soap_receiver_fault(soap, "No such profile", NULL);
    resp->Options = soap_malloc(soap, sizeof(*resp->Options));
    memset(resp->Options, 0, sizeof(*resp->Options));
    resp->Options->BoundsRange = soap_malloc(soap, sizeof(*resp->Options->BoundsRange));
    resp->Options->BoundsRange->XRange = fixed_range(soap, 0);
    resp->Options->BoundsRange->YRange = fixed_range(soap, 0);
    resp->Options->BoundsRange->WidthRange = fixed_range(soap, g_media_width);
    resp->Options->BoundsRange->HeightRange = fixed_range(soap, g_media_height);
    resp->Options->__sizeVideoSourceTokensAvailable = 1;
    resp->Options->VideoSourceTokensAvailable = soap_malloc(soap, sizeof(char*));
    resp->Options->VideoSourceTokensAvailable[0] = "video_source_0";
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6
__trt__GetServiceCapabilities(struct soap* soap, struct _trt__GetServiceCapabilities* req,
                              struct _trt__GetServiceCapabilitiesResponse* resp) {
    (void)req;
    resp->Capabilities = soap_malloc(soap, sizeof(*resp->Capabilities));
    memset(resp->Capabilities, 0, sizeof(*resp->Capabilities));
    resp->Capabilities->ProfileCapabilities =
        soap_malloc(soap, sizeof(*resp->Capabilities->ProfileCapabilities));
    memset(resp->Capabilities->ProfileCapabilities, 0,
           sizeof(*resp->Capabilities->ProfileCapabilities));
    resp->Capabilities->StreamingCapabilities =
        soap_malloc(soap, sizeof(*resp->Capabilities->StreamingCapabilities));
    memset(resp->Capabilities->StreamingCapabilities, 0,
           sizeof(*resp->Capabilities->StreamingCapabilities));
    enum xsd__boolean* no = soap_malloc(soap, sizeof(*no));
    *no = xsd__boolean__false_;
    enum xsd__boolean* yes1 = soap_malloc(soap, sizeof(*yes1));
    *yes1 = xsd__boolean__true_;
    enum xsd__boolean* yes2 = soap_malloc(soap, sizeof(*yes2));
    *yes2 = xsd__boolean__true_;
    resp->Capabilities->StreamingCapabilities->RTPMulticast = no;
    resp->Capabilities->StreamingCapabilities->RTP_USCORETCP = yes1;
    resp->Capabilities->StreamingCapabilities->RTP_USCORERTSP_USCORETCP = yes2;
    enum xsd__boolean* snapshot = soap_malloc(soap, sizeof(*snapshot));
    *snapshot = xsd__boolean__false_;
    resp->Capabilities->SnapshotUri = snapshot;
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6
__tds__GetNetworkProtocols(struct soap* soap, struct _tds__GetNetworkProtocols* req,
                           struct _tds__GetNetworkProtocolsResponse* resp) {
    (void)req;
    resp->__sizeNetworkProtocols = 2;
    resp->NetworkProtocols = soap_malloc(soap, 2 * sizeof(*resp->NetworkProtocols));
    memset(resp->NetworkProtocols, 0, 2 * sizeof(*resp->NetworkProtocols));
    resp->NetworkProtocols[0].Name = tt__NetworkProtocolType__HTTP;
    resp->NetworkProtocols[0].Enabled = xsd__boolean__true_;
    resp->NetworkProtocols[0].__sizePort = 1;
    resp->NetworkProtocols[0].Port = soap_malloc(soap, sizeof(int));
    *resp->NetworkProtocols[0].Port = 8080;
    resp->NetworkProtocols[1].Name = tt__NetworkProtocolType__RTSP;
    resp->NetworkProtocols[1].Enabled = xsd__boolean__true_;
    resp->NetworkProtocols[1].__sizePort = 1;
    resp->NetworkProtocols[1].Port = soap_malloc(soap, sizeof(int));
    *resp->NetworkProtocols[1].Port = 8554;
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6
__tds__GetNetworkDefaultGateway(struct soap* soap, struct _tds__GetNetworkDefaultGateway* req,
                                struct _tds__GetNetworkDefaultGatewayResponse* resp) {
    (void)req;
    resp->NetworkGateway = soap_malloc(soap, sizeof(*resp->NetworkGateway));
    memset(resp->NetworkGateway, 0, sizeof(*resp->NetworkGateway));
    resp->NetworkGateway->__sizeIPv4Address = 1;
    resp->NetworkGateway->IPv4Address = soap_malloc(soap, sizeof(char*));
    resp->NetworkGateway->IPv4Address[0] = "192.168.137.1";
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __tds__GetDNS(struct soap* soap, struct _tds__GetDNS* req,
                                        struct _tds__GetDNSResponse* resp) {
    (void)req;
    resp->DNSInformation = soap_malloc(soap, sizeof(*resp->DNSInformation));
    memset(resp->DNSInformation, 0, sizeof(*resp->DNSInformation));
    resp->DNSInformation->FromDHCP = xsd__boolean__false_;
    resp->DNSInformation->__sizeDNSManual = 1;
    resp->DNSInformation->DNSManual = soap_malloc(soap, sizeof(*resp->DNSInformation->DNSManual));
    memset(resp->DNSInformation->DNSManual, 0, sizeof(*resp->DNSInformation->DNSManual));
    resp->DNSInformation->DNSManual->Type = tt__IPType__IPv4;
    resp->DNSInformation->DNSManual->IPv4Address = "192.168.137.1";
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __tds__GetHostname(struct soap* soap, struct _tds__GetHostname* req,
                                             struct _tds__GetHostnameResponse* resp) {
    (void)req;
    resp->HostnameInformation = soap_malloc(soap, sizeof(*resp->HostnameInformation));
    memset(resp->HostnameInformation, 0, sizeof(*resp->HostnameInformation));
    resp->HostnameInformation->FromDHCP = xsd__boolean__false_;
    resp->HostnameInformation->Name = "orangepi";
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __tds__GetNTP(struct soap* soap, struct _tds__GetNTP* req,
                                        struct _tds__GetNTPResponse* resp) {
    (void)req;
    resp->NTPInformation = soap_malloc(soap, sizeof(*resp->NTPInformation));
    memset(resp->NTPInformation, 0, sizeof(*resp->NTPInformation));
    resp->NTPInformation->FromDHCP = xsd__boolean__false_;
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __tds__GetDiscoveryMode(struct soap* soap,
                                                  struct _tds__GetDiscoveryMode* req,
                                                  struct _tds__GetDiscoveryModeResponse* resp) {
    (void)soap;
    (void)req;
    resp->DiscoveryMode = tt__DiscoveryMode__Discoverable;
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __tds__GetUsers(struct soap* soap, struct _tds__GetUsers* req,
                                          struct _tds__GetUsersResponse* resp) {
    (void)req;
    resp->__sizeUser = 1;
    resp->User = soap_malloc(soap, sizeof(*resp->User));
    memset(resp->User, 0, sizeof(*resp->User));
    resp->User->Username = "admin";
    resp->User->Password = NULL;
    resp->User->UserLevel = tt__UserLevel__Administrator;
    return SOAP_OK;
}

SOAP_FMAC5 int SOAP_FMAC6 __tds__GetWsdlUrl(struct soap* soap, struct _tds__GetWsdlUrl* req,
                                            struct _tds__GetWsdlUrlResponse* resp) {
    (void)req;
    resp->WsdlUrl =
        soap_strdup(soap, "http://www.onvif.org/onvif/ver10/device/wsdl/devicemgmt.wsdl");
    return SOAP_OK;
}
