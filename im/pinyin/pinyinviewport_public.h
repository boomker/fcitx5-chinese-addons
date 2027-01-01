/*
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */
#ifndef FCITX_PINYIN_VIEWPORT_PUBLIC_H
#define FCITX_PINYIN_VIEWPORT_PUBLIC_H
#include <functional>
#include <cstdint>
#include <fcitx/addoninstance.h>
#include <optional>
#include <span>
#include <string>
#include <fcitx/candidateaction.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <vector>

FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, compactKeyGroup,
                             std::string(fcitx::InputContext *, uint32_t));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateViewportPolicyEnabled,
                             bool(fcitx::InputContext *));
// Borrowed until the current presentation changes on the engine thread.
// A present but empty span means every candidate is deferred.
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateViewportState,
                             std::optional<std::span<const int>>(fcitx::InputContext *, uint64_t &, bool &));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateViewportOrder,
                             std::vector<int>(fcitx::InputContext *, bool &));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateFollowingIndices,
                             std::span<const int>(fcitx::InputContext *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateViewportGeneration,
                             uint64_t(fcitx::InputContext *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidatePinyinAnnotationOnTop,
                             bool(const fcitx::CandidateWord *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateIsPreferredFallback,
                             bool(const fcitx::CandidateWord *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateIsShuangpinCorrection,
                             bool(const fcitx::CandidateWord *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, candidateIsLua,
                             bool(const fcitx::CandidateWord *));
FCITX_ADDON_DECLARE_FUNCTION(
    PinyinEngine, filterAndroidCandidates,
    bool(fcitx::InputContext *, const std::function<bool(const fcitx::CandidateWord &)> &));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, refreshAndroidCandidateFilter,
                             int(fcitx::InputContext *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, replacementPreview,
                             std::optional<std::string>(fcitx::InputContext *));
FCITX_ADDON_DECLARE_FUNCTION(PinyinEngine, refreshCandidatePreedit,
                             void(fcitx::InputContext *));
FCITX_ADDON_DECLARE_FUNCTION(
    PinyinEngine, preeditSyllableActions,
    std::vector<fcitx::CandidateAction>(fcitx::InputContext *));
FCITX_ADDON_DECLARE_FUNCTION(
    PinyinEngine, setCandidateViewport,
    bool(fcitx::InputContext *, int,
         const std::vector<const fcitx::CandidateWord *> &,
         const fcitx::CandidateWord *, bool));
#endif
