/* -*- Mode: C; indent-tabs-mode: nil; c-basic-offset: 2; tab-width: 2 -*- */
/*
 * nimfx-modules.h
 * This file is part of Nimfx.
 *
 * Nimfx is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Nimfx is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 * See the GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program;  If not, see <http://www.gnu.org/licenses/>.
 */

#ifndef __NIMFX_MODULES_H__
#define __NIMFX_MODULES_H__

/* For the modules that the input method server loads. Programs that only want to
 * use the input method need nimfx.h. */
#include <nimfx.h>

#define __NIMFX_MODULES_H_INSIDE__

#include "nimfx-candidates.h"
#include "nimfx-engine.h"
#include "nimfx-popup.h"
#include "nimfx-server.h"
#include "nimfx-service.h"
#include "nimfx-service-ic.h"

#undef __NIMFX_MODULES_H_INSIDE__

#endif /* __NIMFX_MODULES_H__ */
