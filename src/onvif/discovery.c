#include "soapH.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

extern struct Namespace namespaces[];

// 从 main.c 导入的配置
extern char* g_device_xaddrs;

//此函数是soapClient.c中的 是gsoap自动生成的
//因为在discovery阶段 使用的是udp协议 server中不包含 所以这里单独调用一下
SOAP_FMAC5 int SOAP_FMAC6 soap_send___wsdd__ProbeMatches(
    struct soap* soap, const char* soap_endpoint, const char* soap_action,
    struct wsdd__ProbeMatchesType* wsdd__ProbeMatches) {
    struct __wsdd__ProbeMatches soap_tmp___wsdd__ProbeMatches;
    if (soap_action == NULL)
        soap_action = "http://docs.oasis-open.org/ws-dd/ns/discovery/2009/01/ProbeMatches";
    soap_tmp___wsdd__ProbeMatches.wsdd__ProbeMatches = wsdd__ProbeMatches;
    soap_begin(soap);
    soap_set_version(soap, 2);  /* use SOAP1.2 */
    soap->encodingStyle = NULL; /* use SOAP literal style */
    soap_serializeheader(soap);
    soap_serialize___wsdd__ProbeMatches(soap, &soap_tmp___wsdd__ProbeMatches);
    if (soap_begin_count(soap))
        return soap->error;
    if ((soap->mode & SOAP_IO_LENGTH)) {
        if (soap_envelope_begin_out(soap) || soap_putheader(soap) || soap_body_begin_out(soap) ||
            soap_put___wsdd__ProbeMatches(soap, &soap_tmp___wsdd__ProbeMatches,
                                          "-wsdd:ProbeMatches", "") ||
            soap_body_end_out(soap) || soap_envelope_end_out(soap))
            return soap->error;
    }
    if (soap_end_count(soap))
        return soap->error;
    if (soap_connect(soap, soap_endpoint, soap_action) || soap_envelope_begin_out(soap) ||
        soap_putheader(soap) || soap_body_begin_out(soap) ||
        soap_put___wsdd__ProbeMatches(soap, &soap_tmp___wsdd__ProbeMatches, "-wsdd:ProbeMatches",
                                      "") ||
        soap_body_end_out(soap) || soap_envelope_end_out(soap) || soap_end_send(soap))
        return soap_closesock(soap);
    return SOAP_OK;
}

//完整的 XML 请求报文已经收完、解析完、校验完，并且反序列化成了 C 结构体 wsdd__Probe
//客户端probe会发送 messageID + 固定的wsa:To +  wsdd:Types(基本都是发送这个) 或 wsdd:Scopes +
//操作名（接收后执行哪个函数）
// soap为全局的句柄 wsdd__Probe没有用到
// 此函数为接收到probe后的处理函数
int __wsdd__Probe(struct soap* soap, struct wsdd__ProbeType* wsdd__Probe) {
    (void)wsdd__Probe; // 未使用参数，保留以符合 gSOAP 签名

    // 1. 确保 soap->header 存在（所有后续操作的前提）
    if (!soap->header) {
        soap->header = (struct SOAP_ENV__Header*)soap_malloc(soap, sizeof(struct SOAP_ENV__Header));
        soap_default_SOAP_ENV__Header(soap, soap->header);
    }

    // 2. 提取客户端的 MessageID（用于后续 RelatesTo 关联）
    const char* msg_uuid = NULL;
    if (soap->header->wsa__MessageID)
        msg_uuid = soap->header->wsa__MessageID;

    // 3. 获取客户端地址信息
    const char* peer_ip = inet_ntoa(soap->peer.in.sin_addr);
    unsigned short peer_port = ntohs(soap->peer.in.sin_port);
    printf("Received Probe message from %s:%hu\n", peer_ip, peer_port);

    // 4. 构建 WS-Addressing 回复地址
    char peer_endpoint[128];
    snprintf(peer_endpoint, sizeof(peer_endpoint), "soap.udp://%s:%hu", peer_ip, peer_port);

    /* 1. 初始化响应结构体 */
    struct wsdd__ProbeMatchesType ProbeMatches; //后续赋值所有成员 不需要0初始化
    struct wsdd__ProbeMatchType ProbeMatch;
    struct wsa__EndpointReferenceType EndpointReference = {0}; //后续只赋值部分成员 需要0初始化
    struct wsdd__ScopesType Scopes = {0};

    /* 2. 填充 EndpointReference */
    EndpointReference.Address = "urn:uuid:464a4854-4656-4242-4530-313035394100";
    /* 老版本没有 Metadata/PortType/ServiceName 等字段，直接不用赋值 */

    /* 3. 填充 Scopes */
    // ipc给自己的标签 字符串拼接
    Scopes.__item = "onvif://www.onvif.org/type/NetworkVideoTransmitter "
                    "onvif://www.onvif.org/name/My_First_IPC "
                    "onvif://www.onvif.org/hardware/RK_IPC "
                    "onvif://www.onvif.org/location/ShenZhen";
    Scopes.MatchBy = NULL;

    /* 4. 填充 ProbeMatch */
    //告诉客户端：”想继续跟我聊天，请走这些 HTTP/HTTPS 地址，别再往 239.255.255.250 扔广播了”
    //客户端收到后，直接用 TCP 向该地址发 SOAP 请求 （GetCapabilities、GetProfiles…）
    ProbeMatch.XAddrs = g_device_xaddrs;
    ProbeMatch.Types = "tdn:NetworkVideoTransmitter";
    ProbeMatch.MetadataVersion = 1;

    /* 关键点：wsa__EndpointReference 是“结构体”，不是指针 */
    ProbeMatch.wsa__EndpointReference = EndpointReference; /* 直接赋值 */

    ProbeMatch.Scopes = &Scopes;

    ProbeMatches.ProbeMatch = &ProbeMatch;

    //规定只要设备重启、修改网络参数、增删服务能力、升级固件等，就必须 +1
    ProbeMatches.__sizeProbeMatch = 1;

    soap->header->wsa__To = "http://schemas.xmlsoap.org/ws/2004/08/addressing/role/anonymous";
    soap->header->wsa__Action = "http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches";

    if (msg_uuid) {
        //此处分配的内存在soap_end() 时自动释放
        soap->header->wsa__RelatesTo =
            (struct wsa__Relationship*)soap_malloc(soap, sizeof(struct wsa__Relationship));
        //将结构体初始化为默认值
        soap_default_wsa__Relationship(soap, soap->header->wsa__RelatesTo);
        soap->header->wsa__RelatesTo->__item = (char*)msg_uuid;
    } else {
        soap->header->wsa__RelatesTo = NULL;
    }

    // 处理组装后发送
    if (soap_send___wsdd__ProbeMatches(
            soap, peer_endpoint, "http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches",
            &ProbeMatches) == SOAP_OK) {
        printf("Sent ProbeMatches successfully to %s\n", peer_endpoint);
    } else {
        soap_print_fault(soap, stderr);
    }

    return SOAP_OK;
}
