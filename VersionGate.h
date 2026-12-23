/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 SevenValleys
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 *
 * P0 握手版本门禁的单一契约源：分隔符 / 最低版本 / 戳解析与比较 / 拒绝原因标记。
 * header-only 且不依赖 Qt，便于独立单测；服务端与客户端共用一份，避免常量漂移。
 * 设计口径见 docs/handoff/P2-architecture.md §4.1 / §5.1-5.3。
 */

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace deskflow {

//! 握手机器名字段尾部的版本戳分隔符，例：MyPC|sv=20261215。
constexpr auto kVersionStampSeparator = "|sv=";

//! 服务端要求的最低客户端版本；比较时仅第四段（8 位日期戳）参与整数比较。
constexpr auto kMinSupportedClientVersion = "1.27.75.20261213";

//! 门禁判定状态。除 Ok 外一律 fail-closed 拒绝（见 P2-architecture.md D-5）。
enum class VersionGateStatus
{
  Ok,           //!< 戳合法且不低于下限
  NoStamp,      //!< 机器名未携带分隔符
  InvalidStamp, //!< 戳格式非法：不在末尾 / 非恰好 8 位 / 非数字
  BelowMin,     //!< 戳合法但低于 minSupported
  InvalidMin    //!< minSupported 常量本身格式损坏（服务端配置故障）
};

//! 拒绝原因英文标记串（服务端日志与 AC-09/10 可检索口径）。
constexpr auto kVersionGateReasonNoStamp = "no version stamp";
constexpr auto kVersionGateReasonInvalidStamp = "invalid version stamp";
constexpr auto kVersionGateReasonBelowMin = "below minSupported";
constexpr auto kVersionGateReasonInvalidMin = "invalid minSupported";

//! parseVersionGate() 的产出：machineName 为纯机器名（不含戳），供 initProxy 使用。
struct VersionGateParseResult
{
  std::string machineName;
  std::string stamp;
  VersionGateStatus status = VersionGateStatus::NoStamp;
};

//! 严格校验日期戳：恰好 8 位 ASCII 数字，其后无多余字符。
inline bool isVersionStampValid(std::string_view stamp)
{
  if (stamp.size() != 8) {
    return false;
  }
  for (const char c : stamp) {
    if (c < '0' || c > '9') {
      return false;
    }
  }
  return true;
}

//! 从四段版本号提取末段日期戳，如 "1.27.75.20261215" -> "20261215"。
//! 严格校验：必须恰好四段且末段为 8 位数字；输入损坏返回空串以触发 fail-closed。
inline std::string versionStampFrom(std::string_view version)
{
  std::size_t dotCount = 0;
  for (const char c : version) {
    if (c == '.') {
      ++dotCount;
    }
  }
  if (dotCount != 3) {
    return {};
  }
  const auto lastDot = version.rfind('.');
  const auto lastSegment = version.substr(lastDot + 1);
  if (!isVersionStampValid(lastSegment)) {
    return {};
  }
  return std::string(lastSegment);
}

//! 严格解析握手机器名尾部的版本戳。
//! 戳必须位于字符串末尾，形如 kVersionStampSeparator + 恰好 8 位数字；其后无多余字符。
//! 机器名自身含分隔符（CLI 可绕过 GUI 正则）时按首个分隔符截断日志用名，并严格校验末尾戳，
//! 不符合即 InvalidStamp（fail-closed，见 P2-architecture.md R4）。
inline VersionGateParseResult parseVersionGate(std::string_view name)
{
  VersionGateParseResult result;
  const auto separator = std::string_view(kVersionStampSeparator);
  const auto lastSep = name.rfind(separator);

  if (lastSep == std::string_view::npos) {
    result.machineName = std::string(name);
    result.status = VersionGateStatus::NoStamp;
    return result;
  }

  // 日志只保留首个分隔符之前的纯机器名，禁止把原始带戳串写进日志。
  const auto firstSep = name.find(separator);
  result.machineName = std::string(name.substr(0, firstSep));
  if (result.machineName.empty()) {
    // 空机器名不允许，避免 initProxy 拿到空名（异常输入按非法戳拒绝）。
    result.status = VersionGateStatus::InvalidStamp;
    return result;
  }

  const auto stamp = name.substr(lastSep + separator.size());
  if (isVersionStampValid(stamp)) {
    result.stamp = std::string(stamp);
    result.status = VersionGateStatus::Ok;
  } else {
    result.status = VersionGateStatus::InvalidStamp;
  }
  return result;
}

//! 比较客户端戳与 minSupported 第四段的整数大小；minSupported 损坏时 fail-closed。
inline VersionGateStatus compareVersionStamp(
    std::string_view stamp, std::string_view minSupported = kMinSupportedClientVersion
)
{
  const auto minStamp = versionStampFrom(minSupported);
  if (minStamp.empty()) {
    return VersionGateStatus::InvalidMin;
  }
  if (!isVersionStampValid(stamp)) {
    return VersionGateStatus::InvalidStamp;
  }

  // 8 位日期戳最大 99999999，远低于 uint32_t 上限，逐位累加不会溢出。
  std::uint32_t clientValue = 0;
  std::uint32_t minValue = 0;
  for (const char c : stamp) {
    clientValue = clientValue * 10 + static_cast<std::uint32_t>(c - '0');
  }
  for (const char c : minStamp) {
    minValue = minValue * 10 + static_cast<std::uint32_t>(c - '0');
  }
  return clientValue >= minValue ? VersionGateStatus::Ok : VersionGateStatus::BelowMin;
}

//! 状态 -> 拒绝原因英文标记串；Ok 返回空串，未知状态按非法戳 fail-closed。
inline const char *versionGateReason(VersionGateStatus status)
{
  switch (status) {
  case VersionGateStatus::Ok:
    return "";
  case VersionGateStatus::NoStamp:
    return kVersionGateReasonNoStamp;
  case VersionGateStatus::InvalidStamp:
    return kVersionGateReasonInvalidStamp;
  case VersionGateStatus::BelowMin:
    return kVersionGateReasonBelowMin;
  case VersionGateStatus::InvalidMin:
    return kVersionGateReasonInvalidMin;
  }
  return kVersionGateReasonInvalidStamp;
}

//! 状态 -> 短名，供服务端统一门禁日志打印判定结果。
inline const char *versionGateStatusName(VersionGateStatus status)
{
  switch (status) {
  case VersionGateStatus::Ok:
    return "pass";
  case VersionGateStatus::NoStamp:
    return "no-stamp";
  case VersionGateStatus::InvalidStamp:
    return "invalid-stamp";
  case VersionGateStatus::BelowMin:
    return "below-min";
  case VersionGateStatus::InvalidMin:
    return "invalid-min";
  }
  return "invalid-stamp";
}

//! 状态 -> EICV 哨兵 minor：1=no stamp / 2=invalid stamp / 3=below min。
//! InvalidMin 归 3（客户端侧表现与低于下限一致），Ok 返回 0（不用于拒绝）。
inline int versionGateSentinelMinor(VersionGateStatus status)
{
  switch (status) {
  case VersionGateStatus::NoStamp:
    return 1;
  case VersionGateStatus::InvalidStamp:
    return 2;
  case VersionGateStatus::BelowMin:
  case VersionGateStatus::InvalidMin:
    return 3;
  case VersionGateStatus::Ok:
    return 0;
  }
  return 2;
}

//! 用 minSupported 的基段（前三段）拼回可展示的四段客户端版本号，
//! 供服务端日志满足 AC-08「出现解析出的版本 1.27.75.20261215」；戳为空时返回空串。
inline std::string versionGateDisplayVersion(std::string_view stamp)
{
  if (stamp.empty()) {
    return {};
  }
  // 注意：Windows.h 定义了函数式宏 min，局部变量不可命名为 min。
  const std::string_view minVersion(kMinSupportedClientVersion);
  const auto lastDot = minVersion.rfind('.');
  if (lastDot == std::string_view::npos) {
    return std::string(stamp);
  }
  return std::string(minVersion.substr(0, lastDot + 1)) + std::string(stamp);
}

} // namespace deskflow
