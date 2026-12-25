/**
 * Copyright (C) 2026 air/OS Works
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

package org.wpewebkit.wpeview;

import androidx.annotation.NonNull;

/**
 * What is under a page's context menu ({@link WebPageChromeClient#onContextMenu}): empty strings for what is not
 * there.
 */
public final class WPEContextMenu {
    /** What {@link WebPage#runContextCommand} can do. Native code has them in this order. */
    public enum Command {
        CUT,
        COPY,
        PASTE,
        /** The picture as the page shows it: it is not loaded again. */
        COPY_IMAGE,
        SELECT_ALL
    }

    private final String linkUrl;
    private final String linkText;
    private final String imageUrl;
    private final String mediaUrl;
    private final boolean editable;
    private final boolean selection;
    private final int commands;

    WPEContextMenu(@NonNull String linkUrl, @NonNull String linkText, @NonNull String imageUrl, @NonNull String mediaUrl,
                   boolean editable, boolean selection, int commands) {
        this.linkUrl = linkUrl;
        this.linkText = linkText;
        this.imageUrl = imageUrl;
        this.mediaUrl = mediaUrl;
        this.editable = editable;
        this.selection = selection;
        this.commands = commands;
    }

    /** Whether the command can be used there. */
    public boolean has(@NonNull Command command) {
        return (commands & 1 << command.ordinal()) != 0;
    }

    /** The address of the link, or an empty string. */
    @NonNull
    public String getLinkUrl() {
        return linkUrl;
    }

    /** The text (or title) of the link. */
    @NonNull
    public String getLinkText() {
        return linkText;
    }

    /** The address of the image, or an empty string. */
    @NonNull
    public String getImageUrl() {
        return imageUrl;
    }

    /** The address of the video or audio element's media, or an empty string. */
    @NonNull
    public String getMediaUrl() {
        return mediaUrl;
    }

    /** Whether it is in an editable field. */
    public boolean isEditable() {
        return editable;
    }

    /** Whether it is on selected text. */
    public boolean hasSelection() {
        return selection;
    }
}
