#!/bin/bash
# Usage: check_team_membership.sh <github login>
# Writes IS_MEMBER=true to $GITHUB_ENV when the login is an active member of any team below, otherwise false.
# An API error or a 404 counts as not a member.

set -x

USER=$1
TEAMS=(passport ped-stream-sdk-integrations-list ped-engineering-blockchain-list)

IS_MEMBER=false
if [[ $USER =~ ^[A-Za-z0-9-]+$ ]]; then
  for team in "${TEAMS[@]}"; do
    if ! state=$(gh api \
      -H "Accept: application/vnd.github+json" \
      -H "X-GitHub-Api-Version: 2022-11-28" \
      --jq '.state' \
      "/orgs/immutable/teams/${team}/memberships/${USER}"); then
      state=""
    fi
    echo "${team}: ${state:-no active membership, or the check failed (see the gh error above)}"
    if [[ $state == active ]]; then
      IS_MEMBER=true
      break
    fi
  done
fi
echo "$IS_MEMBER"

# Set the environment variable for the GitHub workflow
echo "IS_MEMBER=$IS_MEMBER" >> "$GITHUB_ENV"
