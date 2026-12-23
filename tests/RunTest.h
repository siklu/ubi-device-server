// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 Ceragon Networks Ltd.
 */

#pragma once

/**
 * @brief The four stages of a test, in this order: a description of what is
 * tested, the setup that brings the object to the state the test needs, the
 * expectations (EXPECT_CALL) and the scenario, which calls the tested code.
 * The expectations are set after the setup, so calls made by the setup do not
 * count for them.
 */
template <class SetupType, class ExpectationsType, class ScenarioType>
void RunTest(const char* /*description*/, SetupType&& setup,
             ExpectationsType&& expectations, ScenarioType&& scenario) {
  setup();
  expectations();
  scenario();
}
